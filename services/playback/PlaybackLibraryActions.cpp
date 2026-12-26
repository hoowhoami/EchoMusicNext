#include "PlaybackLibraryActions.h"
#include "PlaybackAddTargetsModel.h"
#include "FavoriteSongIndex.h"
#include "PlaybackService.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QTimer>
#include <utility>
#include <algorithm>
namespace EchoMusic
{
namespace
{
FavoriteSongIndex::Identity favoriteIdentity(const PlaybackTrack &track)
{
    return {track.id, track.hash, track.songId};
}
} // namespace
PlaybackLibraryActions::PlaybackLibraryActions(PlaybackService &playback, ApiClient &api,
                                               UserPlaylistModel &library,
                                               PlaylistMutationService &writer,
                                               SettingsStore &settings, QObject *parent)
    : QAbstractListModel(parent), m_playback(playback), m_api(api), m_library(library),
      m_writer(writer), m_favorites(*library.favoriteSongs())
{
    m_visibleTargets = std::make_unique<PlaybackAddTargetsModel>(*this, settings);
    connect(&api, &ApiClient::sessionChanged, this, &PlaybackLibraryActions::reset);
    connect(&api, &ApiClient::closed, this, &PlaybackLibraryActions::reset);
    connect(&m_favorites, &FavoriteSongIndex::changed, this, [this] {
        if (m_favoriteIntent && !m_favorites.loading()) {
            if (!m_favorites.errorMessage().isEmpty()) {
                m_favoriteIntent.reset();
                m_error = m_favorites.errorMessage();
                emit notice(m_error, true);
            } else
                QTimer::singleShot(0, this, &PlaybackLibraryActions::resumeFavorite);
        }
        emit changed();
    });
    connect(&library, &UserPlaylistModel::changed, this, [this] {
        rebuild();
        if (m_library.state() == UserPlaylistModel::State::Ready && !m_ownedWrite)
            m_favorites.ensureLoaded();
        if (m_favoriteIntent && m_library.cloudIdAt(likedRow()) &&
            !m_favorites.contains(favoriteIdentity(*m_favoriteIntent)))
            QTimer::singleShot(0, this, &PlaybackLibraryActions::resumeFavorite);
    });
    connect(&library, &UserPlaylistModel::defaultPlaylistVisibilityChanged, this, [this] {
        if (!m_busy) {
            for (int row = 0; row < m_library.rowCount(); ++row)
                if (!m_library.defaultPlaylistVisibleAt(row))
                    if (const auto id = m_library.cloudIdAt(row)) {
                        const auto key = "playlist/" + QString::number(id->value);
                        m_selected.remove(key);
                        m_results.remove(key);
                    }
        }
        rebuild();
    });
    connect(playback.queueCatalog(), &PlaybackQueueCatalog::changed, this,
            &PlaybackLibraryActions::rebuild);
    connect(&playback, &PlaybackService::changed, this, &PlaybackLibraryActions::changed);
    connect(&writer, &PlaylistMutationService::completed, this,
            &PlaybackLibraryActions::writeCompleted);
    connect(&m_favorites, &FavoriteSongIndex::filesRemoved, this, [this](const QJsonArray &rows) {
        if (m_ownedWrite && m_favoriteWrite)
            return;
        const auto current = m_playback.currentTrack();
        const auto keys = FavoriteSongIndex::keys(favoriteIdentity(current));
        for (const auto &row : rows) {
            const auto removed = FavoriteSongIndex::keys(
                FavoriteSongIndex::identity(row.toObject().value("song").toObject()));
            for (const auto &key : keys)
                if (removed.contains(key)) {
                    emit favoriteWritten(current, false);
                    return;
                }
        }
    });
    m_favorites.attachMutations(writer);
    connect(&playback, &PlaybackService::changed, &m_favorites,
            [&favorites = m_favorites, &playback] {
                favorites.enrichIdentity(favoriteIdentity(playback.currentTrack()));
            });
    connect(&writer, &PlaylistMutationService::changed, this, [this] {
        if (!m_ownedWrite)
            return;
        const auto state = m_writer.state();
        if (state == PlaylistMutationService::State::Ready && !m_writer.errorMessage().isEmpty())
            writeFailed(m_writer.errorMessage());
    });
    auto *extensions = m_playback.favoriteExtensions();
    connect(extensions, &PlaybackFavoriteExtensions::changed, this,
            &PlaybackLibraryActions::changed);
    connect(extensions, &PlaybackFavoriteExtensions::notice, this, &PlaybackLibraryActions::notice);
    connect(&playback, &PlaybackService::changed, this,
            [this, extensions] { extensions->setCurrent(m_playback.currentTrack()); });
    extensions->setCurrent(m_playback.currentTrack());
    reset();
}
PlaybackLibraryActions::~PlaybackLibraryActions() = default;
int PlaybackLibraryActions::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_targets.size();
}
QHash<int, QByteArray> PlaybackLibraryActions::roleNames() const
{
    return {{TargetKey, "targetKey"},         {TargetTitle, "targetTitle"},
            {TargetSection, "targetSection"}, {TargetCount, "songCount"},
            {TargetSelected, "selected"},     {TargetResult, "resultText"},
            {TargetFailed, "failed"}};
}
QVariant PlaybackLibraryActions::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_targets.size())
        return {};
    const auto &t = m_targets[index.row()];
    switch (role) {
    case TargetKey:
        return t.key;
    case TargetTitle:
        return t.title;
    case TargetSection:
        return t.section;
    case TargetCount:
        return t.count;
    case TargetSelected:
        return m_selected.contains(t.key);
    case TargetResult:
        return m_results.value(t.key).text;
    case TargetFailed:
        return !m_results.value(t.key).failed.isEmpty();
    default:
        return {};
    }
}
QAbstractItemModel *PlaybackLibraryActions::visibleTargets() const
{
    return m_visibleTargets.get();
}
int PlaybackLibraryActions::visibleTargetCount() const
{
    return m_visibleTargets->rowCount() - m_sectionCount;
}
void PlaybackLibraryActions::toggleSection(const QString &section)
{
    m_visibleTargets->toggleSection(section);
    emit changed();
}
bool PlaybackLibraryActions::favorite() const
{
    return favoriteTrack(m_playback.currentTrack());
}
int PlaybackLibraryActions::selectedCount() const
{
    int count = 0;
    for (const auto &t : m_targets)
        if (m_selected.contains(t.key))
            ++count;
    return count;
}
bool PlaybackLibraryActions::hasFailures() const
{
    for (const auto &r : m_results)
        if (!r.failed.isEmpty())
            return true;
    return false;
}
void PlaybackLibraryActions::notifyRows()
{
    if (rowCount())
        emit dataChanged(index(0), index(rowCount() - 1));
    emit changed();
}
void PlaybackLibraryActions::reset()
{
    ++m_prepareEpoch;
    m_revision = m_api.sessionRevision();
    m_likedId = 0;
    m_favoriteIntent.reset();
    m_ownedWrite = m_busy = m_favoriteWrite = false;
    m_multiple = false;
    m_pending.clear();
    m_selected.clear();
    m_results.clear();
    m_songs.clear();
    m_writeSongs.clear();
    m_remaining.clear();
    m_failed.clear();
    m_writeTargets.clear();
    m_currentTarget.clear();
    m_removing = false;
    m_error.clear();
    rebuild();
}
int PlaybackLibraryActions::likedRow() const
{
    // Single shared lookup in the library model; the player's like state and
    // the favorites page must resolve the same row.
    return m_library.likedRow();
}
void PlaybackLibraryActions::rebuild()
{
    QList<Target> rows;
    auto *catalog = m_playback.queueCatalog();
    for (int row = 0; m_playbackQueues && row < catalog->rowCount(); ++row) {
        const auto i = catalog->index(row);
        const auto key = catalog->data(i, Qt::UserRole + 1).toString();
        if (key.startsWith("fm/"))
            continue;
        rows.append({"queue/" + key, catalog->data(i, Qt::UserRole + 2).toString(), tr("播放队列"),
                     0, catalog->data(i, Qt::UserRole + 3).toInt()});
    }
    QList<int> playlistRows;
    for (int row = 0; row < m_library.rowCount(); ++row)
        if (m_library.defaultPlaylistVisibleAt(row) && m_library.cloudIdAt(row))
            playlistRows.append(row);
    std::sort(playlistRows.begin(), playlistRows.end(),
              [this](int left, int right) { return m_library.displayLessThan(left, right); });
    for (const int row : playlistRows) {
        const auto id = m_library.cloudIdAt(row);
        const auto i = m_library.index(row);
        rows.append({"playlist/" + QString::number(id->value),
                     m_library.data(i, UserPlaylistModel::TitleRole).toString(), tr("我的歌单"),
                     id->value, m_library.data(i, UserPlaylistModel::SongCountRole).toInt()});
    }
    beginResetModel();
    m_sectionCount = 0;
    QString previousSection;
    for (const auto &target : rows) {
        if (target.section != previousSection)
            ++m_sectionCount;
        previousSection = target.section;
    }
    m_targets = std::move(rows);
    endResetModel();
    emit changed();
}
void PlaybackLibraryActions::refreshFavorites()
{
    const auto list = m_library.cloudIdAt(likedRow());
    if (list)
        m_likedId = list->value;
    m_favorites.ensureLoaded();
}
void PlaybackLibraryActions::resumeFavorite()
{
    if (!m_favoriteIntent)
        return;
    const auto song = *m_favoriteIntent;
    m_favoriteIntent.reset();
    if (m_revision != m_api.sessionRevision() ||
        (m_favoriteIntentRequiresCurrent && song.key() != m_playback.currentTrack().key())) {
        emit changed();
        return;
    }
    if (m_favorites.contains(favoriteIdentity(song)) &&
        !m_favorites.fileId(favoriteIdentity(song))) {
        m_error = tr("无法取消收藏：歌曲缺少歌单文件标识");
        emit notice(m_error, true);
        emit changed();
        return;
    }
    toggleFavoriteTrack(song, m_favoriteIntentRequiresCurrent);
    emit changed();
}
bool PlaybackLibraryActions::favoriteEnabled() const
{
    return m_playback.hasTrack() && favoriteAvailable() && !favoriteLoading() && !favoriteBusy() &&
           (PlaybackFavoriteExtensions::custom(m_playback.currentTrack()) || !m_busy);
}
QString PlaybackLibraryActions::favoriteText() const
{
    if (!favoriteAvailable())
        return tr("此曲目不支持收藏");
    if (favoriteLoading())
        return tr("正在读取收藏状态");
    if (favoriteBusy())
        return tr("正在保存收藏状态");
    if (PlaybackFavoriteExtensions::custom(m_playback.currentTrack()) && !favoriteError().isEmpty())
        return favoriteError();
    return favorite() ? tr("取消收藏") : tr("收藏");
}
bool PlaybackLibraryActions::favoriteAvailable() const
{
    const auto track = m_playback.currentTrack();
    return PlaybackFavoriteExtensions::custom(track)
               ? m_playback.favoriteExtensions()->state(track).available
               : track.playable();
}
bool PlaybackLibraryActions::favoriteKnown() const
{
    const auto track = m_playback.currentTrack();
    return !PlaybackFavoriteExtensions::custom(track) ||
           m_playback.favoriteExtensions()->state(track).known;
}
bool PlaybackLibraryActions::favoriteLoading() const
{
    const auto track = m_playback.currentTrack();
    return PlaybackFavoriteExtensions::custom(track)
               ? m_playback.favoriteExtensions()->state(track).loading
               : m_favoriteIntent.has_value();
}
bool PlaybackLibraryActions::favoriteBusy() const
{
    const auto track = m_playback.currentTrack();
    return PlaybackFavoriteExtensions::custom(track)
               ? m_playback.favoriteExtensions()->state(track).busy
               : m_busy && m_favoriteWrite;
}
QString PlaybackLibraryActions::favoriteError() const
{
    const auto track = m_playback.currentTrack();
    return PlaybackFavoriteExtensions::custom(track)
               ? m_playback.favoriteExtensions()->state(track).error
               : m_error;
}
bool PlaybackLibraryActions::favoriteTrack(const PlaybackTrack &track) const
{
    if (PlaybackFavoriteExtensions::custom(track))
        return m_playback.favoriteExtensions()->state(track).favorite;
    return m_favorites.contains(favoriteIdentity(track));
}
void PlaybackLibraryActions::toggleFavorite()
{
    // Preserve the shared unauthenticated entry behavior even with no track.
    toggleFavoriteTrack(m_playback.currentTrack(), true);
}
void PlaybackLibraryActions::toggleFavoriteTrack(const PlaybackTrack &song, bool requireCurrent)
{
    if (PlaybackFavoriteExtensions::custom(song)) {
        m_playback.favoriteExtensions()->toggle(song, requireCurrent);
        return;
    }
    if (!m_api.currentAccountUserId()) {
        emit loginRequested();
        return;
    }
    if (m_busy || m_favoriteIntent || !song.playable())
        return;
    const auto list = m_library.cloudIdAt(likedRow());
    if (!list) {
        m_favoriteIntent = song;
        m_favoriteIntentRequiresCurrent = requireCurrent;
        refreshFavorites();
        emit changed();
        return;
    }
    if (song.hash.isEmpty()) {
        emit notice(tr("此曲目不支持收藏"), true);
        return;
    }
    m_likedId = list->value;
    m_removing = favoriteTrack(song);
    if (m_removing && !m_favorites.fileId(favoriteIdentity(song))) {
        m_favoriteIntent = song;
        m_favoriteIntentRequiresCurrent = requireCurrent;
        m_favorites.ensureLoaded(true);
        return;
    }
    const bool accepted =
        m_removing
            ? m_writer.removeTracks({m_likedId}, {{m_favorites.fileId(favoriteIdentity(song))}})
            : m_writer.addTracks({m_likedId}, {{song.title, song.hash, song.albumId, song.songId}});
    if (!accepted) {
        m_error = m_writer.errorMessage().isEmpty() ? tr("歌单正在处理中，请稍后重试")
                                                    : m_writer.errorMessage();
        emit notice(m_error, true);
        emit changed();
        return;
    }
    m_writeSongs = {song};
    m_favoriteWrite = m_ownedWrite = m_busy = true;
    m_favorites.beginPending(favoriteIdentity(song), song.toCatalog(), !m_removing);
    m_error.clear();
    emit changed();
}
void PlaybackLibraryActions::prepareTracks(const PlaybackTracks &tracks, bool playbackQueues)
{
    if (m_busy || tracks.isEmpty())
        return;
    ++m_prepareEpoch;
    m_playbackQueues = playbackQueues;
    m_songs.clear();
    for (const auto &track : tracks)
        if (track.playable())
            m_songs.append(track);
    if (m_songs.isEmpty())
        return;
    m_selected.clear();
    m_results.clear();
    m_multiple = false;
    m_error.clear();
    rebuild();
    if (m_api.currentAccountUserId() && m_library.state() == UserPlaylistModel::State::Idle)
        m_library.reload();
    emit dialogRequested();
}
void PlaybackLibraryActions::prepareCurrent()
{
    if (m_busy || !m_playback.hasTrack())
        return;
    const auto track = m_playback.currentTrack();
    if (!track.payloadLoaded) {
        const auto epoch = ++m_prepareEpoch;
        const auto session = m_api.sessionRevision();
        m_playback.queue()->requestTrack(m_playback.queue()->currentIndex(), this,
                                         [this, epoch, session](auto full, auto error) {
                                             if (epoch != m_prepareEpoch ||
                                                 session != m_api.sessionRevision())
                                                 return;
                                             if (!error.isEmpty()) {
                                                 m_error = error;
                                                 emit notice(error, true);
                                                 return;
                                             }
                                             prepareTracks({full}, true);
                                         });
        return;
    }
    ++m_prepareEpoch;
    m_playbackQueues = true;
    m_songs = {track};
    m_selected.clear();
    m_results.clear();
    m_multiple = false;
    m_error.clear();
    rebuild();
    if (m_api.currentAccountUserId() && m_library.state() == UserPlaylistModel::State::Idle)
        m_library.reload();
    emit dialogRequested();
}
void PlaybackLibraryActions::prepareViewedQueue()
{
    if (m_busy || !m_playback.queueCatalog()->viewModel())
        return;
    const auto epoch = ++m_prepareEpoch;
    const auto session = m_api.sessionRevision();
    m_playback.queueCatalog()->viewModel()->requestTracks(
        this, [this, epoch, session](auto tracks, auto error) {
            if (epoch != m_prepareEpoch || session != m_api.sessionRevision())
                return;
            if (!error.isEmpty()) {
                m_error = error;
                emit notice(error, true);
                return;
            }
            prepareTracks(tracks, true);
        });
}
void PlaybackLibraryActions::setMultiple(bool value)
{
    if (!m_busy && m_multiple != value) {
        m_multiple = value;
        m_selected.clear();
        m_results.clear();
        notifyRows();
    }
}
void PlaybackLibraryActions::enqueuePrepared(bool next)
{
    if (!queueActionsAvailable())
        return;
    // Take the prepared selection once: closing the popup may be animated, and
    // neither a later current-track change nor a second click may replace it.
    const auto songs = std::exchange(m_songs, PlaybackTracks{});
    m_selected.clear();
    m_playback.enqueueTracks(songs, next);
    notifyRows();
    emit completed();
}
void PlaybackLibraryActions::selectAll(bool checked)
{
    if (m_busy || !m_multiple || !m_results.isEmpty())
        return;
    m_selected.clear();
    if (checked)
        for (const auto &t : m_targets)
            m_selected.insert(t.key);
    notifyRows();
}
void PlaybackLibraryActions::choose(int row)
{
    if (m_busy || row < 0 || row >= m_targets.size() || m_songs.isEmpty())
        return;
    const auto key = m_targets[row].key;
    if (m_multiple) {
        if (!m_results.isEmpty())
            return;
        if (m_selected.contains(key))
            m_selected.remove(key);
        else
            m_selected.insert(key);
        notifyRows();
    } else {
        m_selected = {key};
        submitSelection();
    }
}
void PlaybackLibraryActions::submitSelection()
{
    if (m_busy || m_songs.isEmpty() || !selectedCount())
        return;
    m_pending.clear();
    m_writeTargets.clear();
    for (const auto &target : m_targets)
        m_writeTargets.insert(target.key, target);
    for (const auto &t : m_targets)
        if (m_selected.contains(t.key) &&
            (!hasFailures() || !m_results.value(t.key).failed.isEmpty()))
            m_pending.enqueue(t.key);
    if (m_pending.isEmpty())
        return;
    m_busy = true;
    m_favoriteWrite = false;
    m_removing = false;
    m_error.clear();
    m_currentTarget.clear();
    nextWrite();
}
void PlaybackLibraryActions::nextWrite()
{
    if (!m_busy)
        return;
    if (m_revision != m_api.sessionRevision()) {
        reset();
        return;
    }
    if (m_remaining.isEmpty()) {
        if (!m_currentTarget.isEmpty())
            m_results[m_currentTarget] = {
                m_failed.isEmpty() ? tr("添加成功") : tr("%1 首添加失败").arg(m_failed.size()),
                m_failed};
        m_currentTarget.clear();
        m_failed.clear();
        if (m_pending.isEmpty()) {
            m_busy = false;
            const auto liked = m_library.cloudIdAt(likedRow());
            if (liked && m_selected.contains("playlist/" + QString::number(liked->value))) {
                bool missingFile = false;
                for (const auto &song : m_songs)
                    missingFile |=
                        favoriteTrack(song) && !m_favorites.fileId(favoriteIdentity(song));
                if (missingFile)
                    m_favorites.ensureLoaded(true);
                else
                    m_favorites.ensureLoaded();
            }
            notifyRows();
            int failed = 0;
            for (const auto &result : std::as_const(m_results))
                failed += result.failed.size();
            emit notice(failed ? tr("添加完成，%1 首添加失败").arg(failed) : tr("添加成功"),
                        failed > 0);
            if (!hasFailures())
                emit completed();
            return;
        }
        m_currentTarget = m_pending.dequeue();
        m_remaining = m_results.value(m_currentTarget).failed.isEmpty()
                          ? m_songs
                          : m_results.value(m_currentTarget).failed;
    }
    const auto target = m_writeTargets.constFind(m_currentTarget);
    if (target == m_writeTargets.cend()) {
        writeFailed(tr("添加目标已不存在"));
        return;
    }
    if (!target->cloudId) {
        const bool ok = m_playback.queueCatalog()->appendTo(target->key.mid(6), m_remaining);
        if (!ok)
            m_failed = m_remaining;
        m_remaining.clear();
        notifyRows();
        QTimer::singleShot(0, this, &PlaybackLibraryActions::nextWrite);
        return;
    }
    if (!m_api.currentAccountUserId()) {
        writeFailed(tr("请先登录"));
        return;
    }
    m_writeSongs = m_remaining.mid(0, 300);
    QList<ApiClient::PlaylistTrackInput> inputs;
    for (const auto &song : m_writeSongs)
        inputs.append({song.title, song.hash, song.albumId, song.songId});
    if (!m_writer.addTracks({target->cloudId}, inputs)) {
        writeFailed(m_writer.errorMessage().isEmpty() ? tr("歌单正在处理中，请稍后重试")
                                                      : m_writer.errorMessage());
        return;
    }
    m_ownedWrite = true;
    m_results[m_currentTarget] = {tr("添加中…"), {}};
    notifyRows();
}
void PlaybackLibraryActions::writeCompleted(const QByteArray &bytes)
{
    if (!m_ownedWrite || m_revision != m_api.sessionRevision())
        return;
    m_ownedWrite = false;
    const auto root = QJsonDocument::fromJson(bytes).object();
    const auto outcomes = root.value("outcomes").toArray();
    const auto expectedId =
        m_favoriteWrite ? m_likedId : m_writeTargets.value(m_currentTarget).cloudId;
    if (m_favoriteWrite) {
        const bool ok =
            m_removing || (outcomes.isEmpty() ||
                           outcomes.first().toObject().value("resource_code").toInt(1) == 1);
        if (ok) {
            if (!m_removing)
                applyFavoriteAdds(outcomes);
            if (m_removing)
                emit favoriteWritten(m_writeSongs.first(), false);
            emit notice(m_removing ? tr("已取消收藏") : tr("收藏成功"), false);
        } else {
            m_error = tr("收藏失败（歌曲错误码 %1）")
                          .arg(outcomes.first().toObject().value("resource_code").toInteger());
            qWarning().noquote() << "Playlist track rejected"
                                 << QString::fromUtf8(
                                        QJsonDocument(root).toJson(QJsonDocument::Compact));
            emit notice(m_error, true);
        }
        m_favoriteWrite = m_busy = false;
        m_favorites.finishPending();
        const bool missingFile =
            ok && !m_removing && !m_favorites.fileId(favoriteIdentity(m_writeSongs.first()));
        m_removing = false;
        if (missingFile)
            m_favorites.ensureLoaded(true);
        emit changed();
        return;
    }
    // Adding to the account's liked playlist is the same membership change as
    // the heart action, including batch/partial successes. Other lists are not.
    const auto liked = m_library.cloudIdAt(likedRow());
    if (liked && expectedId == liked->value) {
        m_likedId = liked->value;
        applyFavoriteAdds(outcomes);
    }
    for (int i = 0; i < m_writeSongs.size(); ++i)
        if (i < outcomes.size() && outcomes[i].toObject().value("resource_code").toInt(1) != 1) {
            m_failed.append(m_writeSongs[i]);
            qWarning().noquote() << "Playlist track rejected"
                                 << QString::fromUtf8(QJsonDocument(outcomes[i].toObject())
                                                          .toJson(QJsonDocument::Compact));
        }
    m_remaining.remove(0, m_writeSongs.size());
    m_writeSongs.clear();
    // Completion is emitted inside the writer's signal stack. Defer the next
    // target until the acknowledgement's signal stack has returned.
    QTimer::singleShot(0, this, &PlaybackLibraryActions::nextWrite);
}
void PlaybackLibraryActions::applyFavoriteAdds(const QJsonArray &outcomes)
{
    QJsonArray entries;
    PlaybackTracks newlyLiked;
    QList<FavoriteSongIndex::Identity> identities;
    for (int i = 0; i < m_writeSongs.size(); ++i) {
        const auto outcome = i < outcomes.size() ? outcomes[i].toObject() : QJsonObject{};
        if (outcome.value("resource_code").toInt(1) != 1)
            continue;
        const auto &song = m_writeSongs[i];
        const auto identity = favoriteIdentity(song);
        if (!m_favorites.committedContains(identity))
            newlyLiked.append(song);
        identities.append(identity);
        entries.append(
            QJsonObject{{"song", song.toCatalog()}, {"file_id", outcome.value("file_id")}});
    }
    m_favorites.add(entries, identities);
    for (const auto &song : newlyLiked)
        emit favoriteWritten(song, true);
}
void PlaybackLibraryActions::writeFailed(const QString &message)
{
    m_error = message;
    emit notice(message, true);
    m_ownedWrite = false;
    m_favorites.finishPending();
    if (!m_currentTarget.isEmpty()) {
        m_failed.append(m_remaining);
        m_results[m_currentTarget] = {tr("添加失败"), m_failed};
    }
    for (const auto &key : m_pending)
        m_results[key] = {tr("尚未添加"), m_songs};
    m_pending.clear();
    m_remaining.clear();
    m_favoriteWrite = m_busy = m_removing = false;
    notifyRows();
}
void PlaybackLibraryActions::fetchMoreTargets()
{
    if (!m_visibleTargets->playlistsCollapsed() && m_library.canFetchMore({}))
        m_library.fetchMore({});
}
} // namespace EchoMusic
