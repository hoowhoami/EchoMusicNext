#include "FavoritesService.h"
#include "FavoriteSongIndex.h"
#include "PlaybackService.h"
#include <QJsonDocument>
#include <QQmlEngine>
#include <QJsonObject>
#include <QUrl>
#include <QCollator>
#include <QTimer>
#include <algorithm>
#include <utility>
namespace EchoMusic
{
FavoritesService::FavoritesService(ApiClient &api, PlaybackService &playback,
                                   UserPlaylistModel &library, PlaylistOrderModel &order,
                                   SongMetadataService &metadata, RouteController &router,
                                   bool network, QObject *parent)
    : QObject(parent), m_api(api), m_playback(playback), m_library(library), m_order(order),
      m_metadata(metadata), m_router(router),
      m_classifications(api, *library.favoriteSongs(), this), m_actions(m_songs, playback, this),
      m_singers(this), m_users(this), m_network(network)
{
    connect(&m_classifications, &FavoriteClassifications::applied, this, [this] {
        projectSongs(false);
        emit changed();
    });
    connect(&m_classifications, &FavoriteClassifications::selectionContentsChanged, this, [this] {
        if (!m_closed && m_active && m_tab == 0) {
            projectSongs(true);
            emit changed();
        }
    });
    m_songs.attachMetadata(&metadata);
    if (auto *database = metadata.sessionDatabase()) {
        m_followStore = std::make_unique<JsonRecordStore>(*database, this);
        m_singers.attachStore(*m_followStore);
        m_users.attachStore(*m_followStore);
        connect(m_followStore.get(), &JsonRecordStore::invalidated, this, [this] {
            m_followSource.reset();
            invalidateFollow();
        });
        m_library.favoriteSongs()->enableSessionStorage(*database);
        m_songs.enableSessionStorage(*database);
        connect(&m_songs, &SongCatalogModel::presentationProgress, this,
                &FavoritesService::publishCover);
        connect(&m_songs, &SongCatalogModel::storageFailed, this, [this](const QString &error) {
            m_error = error;
            emit changed();
        });
    }
    m_songs.setMetadataActive(false);
    QQmlEngine::setObjectOwnership(this, QQmlEngine::CppOwnership);
    m_actions.setQueueContext(tr("我最喜爱"), "queue:favorites");
    connect(&router, &RouteController::pageActivated, this, &FavoritesService::activate);
    connect(&api, &ApiClient::succeeded, this, &FavoritesService::accept);
    connect(&api, &ApiClient::failed, this,
            [this](quint64 id, int, const QByteArray &bytes) { fail(id, bytes); });
    connect(&api, &ApiClient::sessionChanged, this, &FavoritesService::reset);
    connect(&api, &ApiClient::closed, this, &FavoritesService::shutdown);
    connect(&metadata, &SongMetadataService::completed, this, &FavoritesService::acceptMetadata);
    connect(&library, &UserPlaylistModel::changed, this, [this] {
        if (m_closed)
            return;
        projectAlbums();
        emit changed();
    });
    connect(&library, &UserPlaylistModel::coverChanged, this, [this](const QString &global) {
        const auto row = m_library.likedRow();
        if (!m_closed && row >= 0 &&
            m_library.data(m_library.index(row), UserPlaylistModel::GlobalIdRole).toString() ==
                global)
            emit changed();
    });
    connect(m_library.favoriteSongs(), &FavoriteSongIndex::snapshotChanged, this, [this] {
        if (!m_closed && m_active && m_tab == 0)
            syncLikedSongs();
        else
            m_likedLoaded = false;
    });
    connect(m_library.favoriteSongs(), &FavoriteSongIndex::changed, this, [this] {
        if (!m_closed && m_active && m_tab == 0) {
            m_error = m_library.favoriteSongs()->errorMessage();
            emit changed();
        }
    });
    connect(&order, &PlaylistOrderModel::saved, this, [this, &order] {
        if (!m_closed && order.mode() == 1 &&
            (order.listId() == m_likedId || order.listId() == likedListId()))
            m_library.favoriteSongs()->refresh();
    });
}
FavoritesService::~FavoritesService()
{
    shutdown();
}
void FavoritesService::attachPlaylistMutations(PlaylistMutationService &mutations)
{
    disconnect(m_mutationStateConnection);
    m_mutations = &mutations;
    m_library.favoriteSongs()->attachMutations(mutations);
    m_mutationStateConnection =
        connect(&mutations, &PlaylistMutationService::changed, this, [this] {
            if (m_waitAlbum && m_mutations->state() == PlaylistMutationService::State::Ready) {
                m_waitAlbum = false;
                finishCard(m_mutations->errorMessage().isEmpty());
            }
            if (m_removeSession && m_removeSession != m_api.sessionRevision())
                m_removeSession = 0;
            if (m_removeSession && m_mutations->state() == PlaylistMutationService::State::Ready) {
                m_removeSession = 0;
                const auto error = m_mutations->errorMessage();
                emit notice(error.isEmpty() ? tr("已从歌单移除") : error, !error.isEmpty());
            }
            emit changed();
        });
    emit changed();
}
bool FavoritesService::canRemoveSongs() const
{
    return !m_closed && m_active && m_tab == 0 && m_mutations && m_likedLoaded && m_likedId &&
           m_likedId == likedListId();
}
bool FavoritesService::removeBusy() const
{
    return !m_mutations || m_mutations->state() != PlaylistMutationService::State::Ready;
}
bool FavoritesService::removeSongs(const QStringList &ids)
{
    if (!canRemoveSongs() || removeBusy())
        return false;
    const QSet<QString> selected(ids.begin(), ids.end());
    QSet<quint64> seen;
    QList<ApiClient::PlaylistTrackFileId> files;
    for (const auto &value : m_library.favoriteSongs()->rows()) {
        const auto entry = value.toObject();
        if (!selected.contains(entry["song"].toObject()["id"].toString()))
            continue;
        const auto file = entry["file_id"].toInteger();
        if (file <= 0)
            return false;
        if (!seen.contains(quint64(file))) {
            seen.insert(quint64(file));
            files.append(ApiClient::PlaylistTrackFileId{quint64(file)});
        }
    }
    if (files.isEmpty())
        return false;
    m_removeSession = m_api.sessionRevision();
    if (m_mutations->removeTracks({m_likedId}, files))
        return true;
    m_removeSession = 0;
    return false;
}
const QStringList &FavoritesService::tabs()
{
    static const QStringList value{"songs", "singers", "users", "albums", "videos", "audiobooks"};
    return value;
}
bool FavoritesService::hasPending(PendingKind kind) const
{
    for (const auto &pending : m_pending)
        if (pending.kind == kind)
            return true;
    return false;
}
bool FavoritesService::loading() const
{
    if (!m_pending.isEmpty() || (m_active && m_tab == 0 && m_library.favoriteSongs()->loading()))
        return true;
    return m_active && (m_tab == 3 || m_tab == 5) &&
           (m_categoryRequest || m_library.state() == UserPlaylistModel::State::Loading);
}
bool FavoritesService::hasMore() const
{
    if (m_tab == 0)
        return !m_library.favoriteSongs()->complete() && m_library.favoriteSongs()->loading();
    if (m_tab == 4)
        return !m_videoExhausted && m_videoTotal > 0 && m_videoReceived < m_videoTotal;
    return false;
}
void FavoritesService::selectTab(int tab)
{
    if (!m_active || tab < 0 || tab >= tabs().size() || !m_router.current())
        return;
    auto query = m_router.current()->query();
    query["tab"] = tabs().at(tab);
    m_router.replaceQuery(query);
}
void FavoritesService::activate(RouteContext *context)
{
    m_songs.setMetadataActive(!m_closed && m_network && context && context->name() == "favorites");
    if (m_closed)
        return;
    if (!context || context->name() != "favorites") {
        m_active = false;
        cancelAll();
        return;
    }
    const bool replaced = !m_instance.isEmpty() && m_instance != context->instanceId();
    m_instance = context->instanceId();
    m_active = true;
    const int next = tabs().indexOf(context->query().value("tab", "songs").toString());
    if (next >= 0 && next != m_tab)
        m_tab = next;
    projectAlbums();
    if (m_tab != 0)
        m_classifications.close();
    if (replaced) {
        m_classifications.clearSelection();
        refresh();
    } else
        loadTab();
    emit changed();
}
void FavoritesService::loadTab()
{
    if (!m_active || !m_network || m_closed || !m_api.currentAccountUserId())
        return;
    switch (m_tab) {
    case 0:
        requestLikedSongs();
        break;
    case 1:
    case 2:
        if (!m_followLoaded)
            requestFollow();
        break;
    case 3:
    case 5:
        if (m_library.state() == UserPlaylistModel::State::Idle)
            m_library.reload();
        projectAlbums();
        break;
    case 4:
        if (!m_videosLoaded)
            requestVideos();
        break;
    default:
        break;
    }
}
void FavoritesService::invalidateFollow()
{
    const auto ids = m_pending.keys();
    for (auto id : ids)
        if (m_pending.value(id).kind == PendingKind::Follow) {
            m_pending.remove(id);
            m_api.cancel(id);
        }
    m_followLoaded = false;
    if (!cardBusy() && m_active && (m_tab == 1 || m_tab == 2))
        loadTab();
    emit changed();
}
void FavoritesService::requestFollow()
{
    if (hasPending(PendingKind::Follow))
        return;
    const auto request = m_api.socialUsers(ApiClient::SocialList::Follow);
    if (!request) {
        m_error = tr("关注列表加载失败");
        emit changed();
        return;
    }
    m_followToken =
        m_followRefresh.begin(m_api.sessionRevision(), "favorites:follow", !m_followRows.isEmpty())
            .token;
    m_pending.insert(request, {PendingKind::Follow, m_api.sessionRevision()});
    m_error.clear();
    emit changed();
}
void FavoritesService::requestLikedSongs()
{
    auto *favorites = m_library.favoriteSongs();
    favorites->ensureLoaded();
    syncLikedSongs();
}
void FavoritesService::syncLikedSongs()
{
    auto *favorites = m_library.favoriteSongs();
    if (m_songSnapshotGeneration != favorites->generation()) {
        cancelMetadata();
        m_songSnapshotGeneration = favorites->generation();
    }
    m_likedId = favorites->listId();
    m_songRevision = favorites->revision();
    m_songCoverConsistent = favorites->coverConsistent();
    m_songRows = m_metadata.sessionDatabase() ? QJsonArray{} : favorites->rows();
    m_songReceived = favorites->received();
    m_songTotal = quint64(favorites->rows().size());
    m_songHasMore = !favorites->complete() && favorites->loading();
    m_likedLoaded = favorites->complete();
    m_error = favorites->errorMessage();
    projectSongs(true);
    if (m_metadata.sessionDatabase()) {
        if (m_likedLoaded || !m_error.isEmpty())
            m_songs.finishCacheRecovery();
    } else
        completeSongs(m_songRows);
    if (m_likedLoaded)
        publishCover();
    if (m_active && !m_closed && m_tab == 0 && m_network && m_api.currentAccountUserId())
        m_classifications.start();
    emit changed();
}

void FavoritesService::projectSongs(bool preserveSelection)
{
    const auto key = m_classifications.selectedKey();
    const auto filtered = !key.isEmpty();
    m_actions.setQueueContext(
        filtered ? tr("我最喜爱 · %1").arg(m_classifications.selectedName()) : tr("我最喜爱"),
        filtered ? "queue:favorites:" + key : QStringLiteral("queue:favorites"));
    const auto indices = filtered ? m_classifications.selectedIndices() : QList<qsizetype>{};
    if (m_metadata.sessionDatabase()) {
        auto *source = m_library.favoriteSongs();
        if (!source->cached())
            return;
        const auto rows = source->cachedRows();
        if (!filtered) {
            m_songs.replaceCachedRows(rows, preserveSelection);
            return;
        }
        QList<SongDatasetStore::CachedRow> subset;
        subset.reserve(indices.size());
        for (auto i : indices)
            subset.append(rows.at(i));
        m_songs.replaceCachedRows(subset, preserveSelection);
        return;
    }
    QJsonArray songs;
    auto append = [&](const QJsonValue &value) {
        const auto row = value.toObject();
        auto song = row.value("song").toObject();
        song.insert("metadata", row.value("metadata"));
        songs.append(song);
    };
    if (filtered) {
        for (auto i : indices)
            append(m_songRows.at(i));
    } else {
        for (const auto &row : std::as_const(m_songRows))
            append(row);
    }
    m_songs.replaceSongs(songs, preserveSelection);
}

void FavoritesService::requestVideos()
{
    if (hasPending(PendingKind::Video))
        return;
    m_videoToken =
        m_videoRefresh.begin(m_api.sessionRevision(), "favorites:videos", m_videos.totalCount() > 0)
            .token;
    const auto request = m_api.userVideoCollect(1, 30);
    if (!request) {
        m_error = tr("收藏视频加载失败");
        emit changed();
        return;
    }
    m_pending.insert(request, {PendingKind::Video, m_api.sessionRevision()});
    m_error.clear();
    emit changed();
}
void FavoritesService::refresh()
{
    if (m_closed)
        return;
    if (m_tab == 0 && m_songs.retryStorage()) {
        m_error.clear();
        emit changed();
        return;
    }
    m_error.clear();
    switch (m_tab) {
    case 0:
        m_likedLoaded = false;
        cancelAll();
        if (m_active) {
            m_library.favoriteSongs()->refresh();
            syncLikedSongs();
        }
        break;
    case 1:
    case 2:
        m_followLoaded = false;
        cancelAll();
        if (m_active)
            loadTab();
        break;
    case 3:
    case 5:
        cancelCategories();
        m_categories.clear();
        m_albumCountsReady = false;
        m_library.reload();
        projectAlbums();
        break;
    case 4:
        m_videosLoaded = false;
        m_videoExhausted = false;
        m_videoReceived = m_videoTotal = 0;
        cancelAll();
        if (m_active)
            loadTab();
        break;
    default:
        break;
    }
    emit changed();
}
void FavoritesService::loadMore()
{
    if (m_closed || !m_active || !m_network || !m_api.currentAccountUserId())
        return;
    if (m_tab == 4 && hasMore() && !hasPending(PendingKind::Video)) {
        const auto request = m_api.userVideoCollect(quint32(m_videoReceived / 30 + 1), 30);
        if (request)
            m_pending.insert(request, {PendingKind::Video, m_api.sessionRevision()});
        emit changed();
    }
}
void FavoritesService::projectAlbums()
{
    QJsonArray cards, audio;
    QStringList missing;
    for (int row = 0; row < m_library.rowCount(); ++row) {
        const auto i = m_library.index(row);
        if (m_library.data(i, UserPlaylistModel::SourceCodeRole).toUInt() != 2)
            continue;
        // Album routes prefer listCreateListid over the row ID.
        const auto creatorList =
            quint64(m_library.data(i, UserPlaylistModel::CreatorListIdRole).toULongLong());
        const auto cloud =
            quint64(m_library.data(i, UserPlaylistModel::CloudListIdRole).toULongLong());
        const auto id = creatorList ? creatorList : cloud;
        if (!id)
            continue;
        const auto key = QString::number(id);
        if (missing.size() < 50 && !m_categories.contains(key) && !missing.contains(key))
            missing.append(key);
        (m_categories.value(key) == 2 ? audio : cards)
            .append(QJsonObject{
                {"id", key},
                {"time", m_library.data(i, UserPlaylistModel::UpdatedAtRole).toLongLong()},
                {"title", m_library.data(i, UserPlaylistModel::TitleRole).toString()},
                {"cover_url", m_library.data(i, UserPlaylistModel::CoverUrlRole).toString()},
                {"creator", m_library.data(i, UserPlaylistModel::CreatorNameRole).toString()},
            });
    }
    m_albums.replaceCards(sortedCards(cards, 3));
    m_audiobooks.replaceCards(sortedCards(audio, 5));
    // Publish both counts together after the first complete classification.
    // Later additions keep the existing badges while missing IDs are resolved.
    if (m_library.state() != UserPlaylistModel::State::Ready || m_categoryRequest)
        return;
    if (missing.isEmpty()) {
        m_albumCountsReady = true;
    } else if (m_active && !m_closed && m_network && signedIn()) {
        m_categoryBatch = missing;
        m_categoryRequest = m_api.albumCategories(missing);
        if (!m_categoryRequest) {
            m_categoryBatch.clear();
            m_albumCountsReady = true;
        }
    }
}
void FavoritesService::cancelCategories()
{
    m_categoryBatch.clear();
    if (const auto request = std::exchange(m_categoryRequest, 0))
        m_api.cancel(request);
}
void FavoritesService::projectFollow(const QJsonArray &warmRows)
{
    QList<int> singers, users;
    m_singerTotal = 0;
    const auto query = m_singerQuery.trimmed(), other = m_userQuery.trimmed();
    for (int i = 0; i < m_followRows.size(); ++i) {
        const auto row = m_followRows[i].toObject();
        const bool singer = row["artist_id"].toInteger() > 0 &&
                            row["identity_facts"].toObject()["identity_type"].toInteger() == 1;
        if (singer)
            ++m_singerTotal;
        if (row["nickname"].toString().contains(singer ? query : other, Qt::CaseInsensitive))
            (singer ? singers : users).append(i);
    }
    QCollator collator(QLocale(QLocale::Chinese, QLocale::China));
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    auto apply = [&](QList<int> &indices, SocialUserModel &model, int tab) {
        const auto direction = m_sorts.value(tab);
        if (direction)
            std::stable_sort(indices.begin(), indices.end(), [&](int a, int b) {
                const int order =
                    collator.compare(m_followRows[a].toObject()["nickname"].toString(),
                                     m_followRows[b].toObject()["nickname"].toString());
                return direction == 1 ? order < 0 : order > 0;
            });
        if (m_followStore)
            model.borrowSource(*m_followStore, m_followSource, indices, m_followRows, warmRows);
        else {
            QJsonArray rows;
            for (int i : std::as_const(indices))
                rows.append(m_followRows.at(i));
            model.replace(rows);
        }
    };
    QPointer<FavoritesService> owner(this);
    const auto session = m_api.sessionRevision();
    const auto source = m_followSource;
    apply(singers, m_singers, 1);
    if (!owner || session != m_api.sessionRevision() || source != m_followSource ||
        query != m_singerQuery.trimmed() || other != m_userQuery.trimmed())
        return;
    apply(users, m_users, 2);
}
void FavoritesService::setUserQuery(const QString &query)
{
    if (m_userQuery == query)
        return;
    m_userQuery = query;
    projectFollow();
    emit changed();
}
void FavoritesService::setCardSort(int sort)
{
    if (!m_tab || sort < 0 || sort > ((m_tab == 3 || m_tab == 5) ? 4 : 2) || cardSort() == sort)
        return;
    m_sorts[m_tab] = sort;
    if (m_tab < 3)
        projectFollow();
    else if (m_tab == 4)
        projectVideos();
    else
        projectAlbums();
    emit changed();
}
QJsonArray FavoritesService::sortedCards(const QJsonArray &rows, int tab) const
{
    const int sort = m_sorts.value(tab);
    if (!sort)
        return rows;
    QList<QJsonObject> list;
    for (const auto &row : rows)
        list.append(row.toObject());
    QCollator collator(QLocale(QLocale::Chinese, QLocale::China));
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    std::stable_sort(list.begin(), list.end(), [&](const auto &a, const auto &b) {
        if (sort > 2)
            return sort == 3 ? a["time"].toInteger() > b["time"].toInteger()
                             : a["time"].toInteger() < b["time"].toInteger();
        const int order = collator.compare(a["title"].toString(), b["title"].toString());
        return sort == 1 ? order < 0 : order > 0;
    });
    QJsonArray result;
    for (const auto &row : std::as_const(list))
        result.append(row);
    return result;
}
void FavoritesService::projectVideos()
{
    m_videos.replaceCards(sortedCards(m_videoRows, 4));
}
QJsonArray FavoritesService::cardRows() const
{
    QJsonArray rows;
    if (m_tab == 1 || m_tab == 2) {
        const auto &model = m_tab == 1 ? m_singers : m_users;
        QHash<quint64, QString> names;
        for (const auto &value : m_followRows) {
            const auto row = value.toObject();
            names.insert(row[m_tab == 1 ? "artist_id" : "user_id"].toInteger(),
                         row["nickname"].toString());
        }
        for (int i = 0; i < model.count(); ++i) {
            const auto id = model
                                .data(model.index(i), m_tab == 1 ? SocialUserModel::ArtistId
                                                                 : SocialUserModel::UserId)
                                .toULongLong();
            rows.append(QJsonObject{{"id", QString::number(id)}, {"title", names.value(id)}});
        }
    } else {
        const auto &model = m_tab == 3 ? m_albums : m_tab == 5 ? m_audiobooks : m_videos;
        for (int i = 0; i < model.rowCount(); ++i) {
            const auto idx = model.index(i);
            rows.append(
                QJsonObject{{"id", model.data(idx, SongCatalogModel::ResourceId).toString()},
                            {"title", model.data(idx, SongCatalogModel::Title).toString()},
                            {"cover_url", model.data(idx, SongCatalogModel::CoverUrl).toString()}});
        }
    }
    return rows;
}
int FavoritesService::playingCard() const
{
    const auto rows = cardRows();
    const bool album = m_tab == 3 || m_tab == 5;
    const QStringList names = album        ? QStringList{m_playback.album()}
                              : m_tab == 4 ? QStringList{m_playback.title(), m_playback.artist()}
                                           : QStringList{m_playback.artist()};
    int partial = -1, exact = -1;
    for (int i = 0; i < rows.size(); ++i) {
        const auto card = rows[i].toObject();
        if (album && card["id"].toString() == m_playback.albumId())
            return i;
        const auto title = card["title"].toString().trimmed();
        if (title.isEmpty())
            continue;
        for (const auto &name : names) {
            if (name.isEmpty())
                continue;
            if (exact < 0 && !title.compare(name, Qt::CaseInsensitive))
                exact = i;
            if (partial < 0 && (title.contains(name, Qt::CaseInsensitive) ||
                                name.contains(title, Qt::CaseInsensitive)))
                partial = i;
        }
    }
    return exact >= 0 ? exact : partial;
}
bool FavoritesService::prepareCards()
{
    if (m_closed || !m_active || !m_tab || cardBusy() || !signedIn())
        return false;
    discardCards();
    const auto rows = cardRows();
    if (rows.isEmpty())
        return false;
    m_preparedTab = m_tab;
    m_batchSession = m_api.sessionRevision();
    if (m_tab == 1 || m_tab == 2) {
        for (const auto &value : std::as_const(m_followRows)) {
            auto row = value.toObject();
            m_followFacts.insert(
                QString::number(row[m_tab == 1 ? "artist_id" : "user_id"].toInteger()), row);
        }
    } else if (m_tab == 3 || m_tab == 5) {
        for (int i = 0; i < m_library.rowCount(); ++i) {
            const auto index = m_library.index(i);
            if (m_library.data(index, UserPlaylistModel::SourceCodeRole).toInt() != 2)
                continue;
            if (auto cloud = m_library.libraryIdAt(i)) {
                const auto album =
                    m_library.data(index, UserPlaylistModel::CreatorListIdRole).toULongLong();
                m_albumTargets.insert(QString::number(album ? album : cloud->value), *cloud);
            }
        }
    }
    m_batchCards.replaceCards(rows);
    return true;
}
void FavoritesService::discardCards()
{
    m_batchCards.replaceCards({});
    if (cardBusy())
        return;
    m_preparedTab = 0;
    m_batchSession = 0;
    m_albumTargets.clear();
    m_followFacts.clear();
}
bool FavoritesService::removeCards(const QStringList &ids)
{
    if (!m_active || m_closed || !m_network || !signedIn() || !m_tab || m_tab != m_preparedTab ||
        m_batchSession != m_api.sessionRevision() || ids.isEmpty() || cardBusy())
        return false;
    for (const auto &id : ids)
        if (!id.toULongLong() || m_batchCards.indexOf(id) < 0)
            return false;
    m_batchTab = m_tab;
    m_batchRemaining = ids;
    m_batchRemaining.removeDuplicates();
    m_batchTotal = m_batchRemaining.size();
    m_batchErrors = 0;
    emit changed();
    continueBatch();
    return true;
}
void FavoritesService::resetCards()
{
    m_batchTab = 0;
    m_cardRequest = 0;
    m_waitAlbum = false;
    m_batchRemaining.clear();
    discardCards();
}
void FavoritesService::finishCard(bool success)
{
    if (!cardBusy())
        return;
    m_cardRequest = 0;
    if (!success)
        ++m_batchErrors;
    QTimer::singleShot(0, this, &FavoritesService::continueBatch);
}
void FavoritesService::continueBatch()
{
    if (!cardBusy() || m_cardRequest || m_waitAlbum)
        return;
    if (m_closed || m_batchSession != m_api.sessionRevision()) {
        resetCards();
        return;
    }
    if (m_batchRemaining.isEmpty()) {
        const auto tab = m_batchTab;
        resetCards();
        if (tab < 3)
            invalidateFollow();
        else if (tab == 4)
            invalidateVideos();
        else
            m_library.reload();
        emit notice(m_batchErrors ? tr("共 %1 项，%2 项未完成").arg(m_batchTotal).arg(m_batchErrors)
                                  : tr("已处理 %1 项").arg(m_batchTotal),
                    m_batchErrors > 0);
        emit changed();
        return;
    }
    const auto key = m_batchRemaining.takeFirst();
    if (m_batchTab == 3 || m_batchTab == 5) {
        if (m_mutations && m_albumTargets.contains(key)) {
            m_waitAlbum = true;
            if (m_mutations->remove(m_albumTargets.value(key)))
                return;
            m_waitAlbum = false;
        }
    } else if (m_cardWriter) {
        m_cardRequest = m_cardWriter(m_batchTab, key.toULongLong(), m_followFacts.value(key));
        if (m_cardRequest)
            return;
    }
    finishCard(false);
}
bool FavoritesService::canAdjustSongOrder() const
{
    const auto row = m_library.likedRow();
    if (row < 0)
        return false;
    const auto id = m_library.cloudIdAt(row);
    // cloudIdAt requires account ownership and source_code==1;
    // reordering also requires a positive liked-list ID.
    return id.has_value() && id->value > 0;
}
quint64 FavoritesService::likedListId() const
{
    const auto row = m_library.likedRow();
    if (row < 0)
        return 0;
    const auto id = m_library.cloudIdAt(row);
    return id ? id->value : 0;
}
QString FavoritesService::likedTitle() const
{
    const auto row = m_library.likedRow();
    if (row < 0)
        return {};
    return m_library.data(m_library.index(row), UserPlaylistModel::TitleRole).toString();
}
QString FavoritesService::coverUrl() const
{
    const auto row = m_library.likedRow();
    return row < 0
               ? QString()
               : m_library.data(m_library.index(row), UserPlaylistModel::CoverUrlRole).toString();
}
void FavoritesService::invalidateVideos(const QString &id, bool collected)
{
    if (m_closed)
        return;
    if (!id.isEmpty()) {
        if (collected)
            m_videoRefresh.restore({id});
        else {
            m_videoRefresh.remove({id});
            for (qsizetype i = m_videoRows.size(); i-- > 0;) {
                if (m_videoRows.at(i).toObject().value("id").toVariant().toString() == id)
                    m_videoRows.removeAt(i);
            }
            projectVideos();
        }
    }
    m_videoRefresh.cancel();
    const auto ids = m_pending.keys();
    for (auto id : ids)
        if (m_pending[id].kind == PendingKind::Video) {
            m_pending.remove(id);
            m_api.cancel(id);
        }
    m_videosLoaded = m_videoExhausted = false;
    m_videoReceived = m_videoTotal = 0;
    if (m_active && m_tab == 4 && !cardBusy())
        loadTab();
    emit changed();
}
void FavoritesService::setSingerQuery(const QString &query)
{
    if (m_closed || m_singerQuery == query)
        return;
    m_singerQuery = query;
    projectFollow();
    emit changed();
}
void FavoritesService::cancelMetadata()
{
    delete m_coverRead.data();
    ++m_songGeneration;
    const auto tickets = m_metadataRequests.keys();
    m_metadataRequests.clear();
    m_metadataScheduled.clear();
    for (auto ticket : tickets)
        m_metadata.cancel(ticket);
}
void FavoritesService::completeSongs(const QJsonArray &entries)
{
    if (m_closed || !m_active || !m_network || !signedIn())
        return;
    QStringList ids;
    for (const auto &value : entries) {
        const auto entry = value.toObject();
        auto song = entry.value("song").toObject();
        song["metadata"] = entry.value("metadata");
        const auto id = song.value("id").toString();
        if (!id.isEmpty() && !m_metadataScheduled.contains(id) &&
            SongMetadataService::needsCompletion(song)) {
            m_metadataScheduled.insert(id);
            ids.append(id);
        }
    }
    if (const auto ticket = m_metadata.request(ids))
        m_metadataRequests.insert(ticket, {m_api.sessionRevision(), m_songGeneration});
}
void FavoritesService::resumeMetadata()
{
    completeSongs(m_songRows);
}
void FavoritesService::acceptMetadata(quint64 ticket, const QJsonArray &values)
{
    if (!m_metadataRequests.contains(ticket))
        return;
    const auto pending = m_metadataRequests.take(ticket);
    if (m_closed || !m_active || pending.session != m_api.sessionRevision() ||
        pending.generation != m_songGeneration)
        return;
    QHash<QString, QJsonObject> presentations;
    for (const auto &value : values) {
        const auto presentation = value.toObject();
        presentations.insert(presentation.value("id").toString(), presentation);
    }
    // Keep accepted source pages current before notifying the model. A later
    // page/global reorder must not restore the pre-completion presentation.
    for (qsizetype i = 0; i < m_songRows.size(); ++i) {
        auto entry = m_songRows[i].toObject();
        auto song = entry.value("song").toObject();
        const auto found = presentations.constFind(song.value("id").toString());
        if (found == presentations.cend())
            continue;
        song["metadata"] = entry.value("metadata");
        auto completed = SongMetadataService::completeSong(song, *found);
        entry["metadata"] = completed.take("metadata");
        entry["song"] = completed;
        m_songRows[i] = entry;
    }
    m_library.favoriteSongs()->applyPresentations(values);
    m_songs.applyPresentations(values);
    if (m_metadataRequests.isEmpty())
        publishCover();
}
void FavoritesService::publishCover()
{
    if (m_closed || !m_active || !m_likedLoaded || !m_likedId || !m_songRevision ||
        !m_songCoverConsistent)
        return;
    if (m_metadata.sessionDatabase()) {
        auto *favorites = m_library.favoriteSongs();
        if (!favorites->cached())
            return;
        delete m_coverRead.data();
        auto *request = new QObject(this);
        m_coverRead = request;
        const QPointer<QObject> guard(request);
        const auto session = m_api.sessionRevision(), list = m_likedId,
                   generation = favorites->generation();
        const auto revision = *m_songRevision;
        favorites->requestCover(
            request, [this, guard, session, list, generation, revision](QString cover) {
                if (!guard)
                    return;
                guard->deleteLater();
                if (m_closed || !m_active || session != m_api.sessionRevision() ||
                    list != m_likedId || generation != m_library.favoriteSongs()->generation() ||
                    !m_songRevision || revision != *m_songRevision)
                    return;
                m_library.publishAutoCover({list}, revision, cover, session);
            });
        return;
    }
    QString cover;
    std::optional<qint64> position;
    bool found = false;
    for (const auto &value : std::as_const(m_songRows)) {
        const auto entry = value.toObject();
        const auto candidate = entry.value("song").toObject().value("cover_url").toString();
        const QUrl url(candidate);
        if (!url.isValid() || (url.scheme() != "https" && url.scheme() != "http"))
            continue;
        const auto sort = entry.value("sort_index");
        const auto current =
            sort.isDouble() ? std::optional<qint64>(sort.toInteger()) : std::nullopt;
        if (!found || (current && (!position || *current < *position))) {
            cover = candidate;
            position = current;
            found = true;
        }
    }
    m_library.publishAutoCover({m_likedId}, *m_songRevision, cover, m_api.sessionRevision());
}
void FavoritesService::cancelAll()
{
    m_classifications.close();
    cancelCategories();
    cancelMetadata();
    m_followRefresh.cancel();
    for (const auto id : m_pending.keys()) {
        m_pending.remove(id);
        m_api.cancel(id);
    }
}
void FavoritesService::reset()
{
    m_classifications.reset();
    resetCards();
    m_userQuery.clear();
    m_sorts.clear();
    cancelCategories();
    m_categories.clear();
    const bool hadCounts = std::exchange(m_albumCountsReady, false);
    m_audiobooks.replaceCards({});
    m_albums.replaceCards({});
    m_songs.finishCacheRecovery();
    if (!hadCounts && m_pending.isEmpty() && !m_likedLoaded && !m_followLoaded && !m_videosLoaded &&
        m_songRows.isEmpty() && !m_songs.totalCount() && m_metadataRequests.isEmpty() &&
        m_singerQuery.isEmpty() && m_videoRows.isEmpty() && m_followRows.isEmpty())
        return;
    cancelAll();
    m_videoRefresh.reset();
    m_followRefresh.reset();
    m_followSource.reset();
    m_likedId = 0;
    m_songTotal = m_songReceived = 0;
    m_songRows = {};
    m_songHasMore = false;
    m_videoTotal = m_videoReceived = 0;
    m_videoRows = {};
    m_songs.clear();
    m_albums.replaceCards({});
    m_videos.replaceCards({});
    m_singers.replace({});
    m_users.replace({});
    m_followRows = {};
    m_singerQuery.clear();
    m_singerTotal = 0;
    m_likedLoaded = m_followLoaded = m_videosLoaded = m_videoExhausted = false;
    m_error.clear();
    if (m_active && m_router.current() && m_router.current()->name() == "favorites")
        loadTab();
    emit changed();
}
void FavoritesService::accept(quint64 id, const QByteArray &bytes)
{
    if (id && id == m_cardRequest) {
        finishCard(true);
        return;
    }
    if (id && id == m_categoryRequest) {
        m_categoryRequest = 0;
        const auto values = QJsonDocument::fromJson(bytes).object();
        for (const auto &key : std::as_const(m_categoryBatch))
            m_categories.insert(key, values.value(key).toInt());
        m_categoryBatch.clear();
        projectAlbums();
        emit changed();
        return;
    }
    if (!m_pending.contains(id))
        return;
    const auto pending = m_pending.take(id);
    if (m_closed || pending.session != m_api.sessionRevision())
        return;
    const auto object = QJsonDocument::fromJson(bytes).object();
    switch (pending.kind) {
    case PendingKind::Follow: {
        const QPointer<FavoritesService> owner(this);
        const auto token = m_followToken;
        m_followRefresh.publish(
            m_followToken, object.value("users").toArray(), true, {},
            [](const auto &row) { return row.toObject().value("user_id").toVariant().toString(); },
            [this](auto rows) {
                if (m_followStore) {
                    m_followSource = m_followStore->create(rows);
                    m_followRows = {};
                    for (const auto &value : rows) {
                        const auto user = value.toObject();
                        QJsonObject identity;
                        for (const auto *key : {"key", "user_id", "artist_id", "following",
                                                "mutual", "nickname", "identity_facts"})
                            if (user.contains(key))
                                identity.insert(key, user.value(key));
                        m_followRows.append(identity);
                    }
                    projectFollow(rows);
                } else {
                    m_followRows = rows;
                    projectFollow();
                }
            });
        if (!owner || pending.session != m_api.sessionRevision() ||
            !m_followRefresh.isCurrent(token))
            return;
        m_followLoaded = true;
        m_error.clear();
        break;
    }
    case PendingKind::Video: {
        const auto page = object.value("page").toObject();
        const auto items = page.value("items").toArray();
        if (!m_videosLoaded)
            m_videoRows = {};
        for (const auto &value : items) {
            const auto item = value.toObject();
            // Video hash and related album-audio ID identify distinct resources.
            // Keep both in card metadata; do not substitute the audio hash for the video hash.
            QString hash;
            for (const auto &variantValue : item.value("variants").toArray()) {
                const auto variant = variantValue.toObject();
                if (variant.value("quality").toString() == QLatin1String("mkv_sd") &&
                    !variant.value("hash").toString().isEmpty())
                    hash = variant.value("hash").toString();
            }
            if (hash.isEmpty())
                for (const auto &variantValue : item.value("variants").toArray())
                    if (variantValue.toObject().value("quality").toString() == QLatin1String("mv"))
                        hash = variantValue.toObject().value("hash").toString();
            auto metadata = item.value("provider_extension").toObject();
            if (!hash.isEmpty())
                metadata.insert("hash", hash);
            if (item.value("related_song").isObject())
                metadata.insert("album_audio_id",
                                item.value("related_song").toObject().value("album_audio_id"));
            m_videoRows.append(QJsonObject{
                {"id", item.value("id")},
                {"title", item.value("title")},
                {"cover_url", item.value("cover_url")},
                {"creator", item.value("artist")},
                {"duration_ms", item.value("duration_ms")},
                {"metadata", metadata},
            });
        }
        m_videoReceived += quint64(items.size());
        if (page.value("total").isDouble()) {
            const auto total = quint64(qMax<qint64>(0, page.value("total").toInteger()));
            m_videoTotal = qMax(m_videoTotal, total);
        }
        m_videoExhausted = items.isEmpty() || (m_videoTotal > 0 && m_videoReceived >= m_videoTotal);
        if (!m_videoRefresh.active())
            m_videoToken =
                m_videoRefresh
                    .begin(m_api.sessionRevision(), "favorites:videos", m_videos.totalCount() > 0)
                    .token;
        m_videoRefresh.publish(
            m_videoToken, m_videoRows, true, {},
            [](const auto &row) { return row.toObject().value("id").toVariant().toString(); },
            [this](auto rows) {
                m_videoRows = rows;
                projectVideos();
            },
            m_videoExhausted);
        m_videosLoaded = true;
        m_error.clear();
        break;
    }
    }
    emit changed();
}
void FavoritesService::fail(quint64 id, const QByteArray &bytes)
{
    if (id && id == m_cardRequest) {
        finishCard(false);
        return;
    }
    if (id && id == m_categoryRequest) {
        // Keep unclassified rows accessible in Albums. Retry on a later visit.
        m_albumCountsReady = true;
        m_categoryRequest = 0;
        m_categoryBatch.clear();
        emit changed();
        return;
    }
    if (!m_pending.contains(id))
        return;
    const auto pending = m_pending.take(id);
    if (m_closed || pending.session != m_api.sessionRevision())
        return;
    m_error = ApiClient::errorMessage(
        bytes, pending.kind == PendingKind::Follow  ? tr("关注列表加载失败")
               : pending.kind == PendingKind::Video ? tr("收藏视频加载失败")
                                                    : tr("收藏歌曲加载失败"));
    emit changed();
    if (m_active && (pending.kind == PendingKind::Follow || pending.kind == PendingKind::Video))
        emit notice(m_error, true);
}
void FavoritesService::shutdown()
{
    resetCards();
    m_removeSession = 0;
    m_songs.setMetadataActive(false);
    if (m_closed)
        return;
    m_closed = true;
    m_classifications.reset();
    cancelAll();
    m_videoRefresh.cancel();
    emit changed();
}
} // namespace EchoMusic

namespace EchoMusic
{
void FavoritesService::registerRoutes(RouteController &router)
{
    router.registerPage({"favorites",
                         "/main/favorites",
                         QUrl("qrc:/qt/qml/EchoMusic/Favorites/FavoritesPage.qml"),
                         {"tab"},
                         true,
                         true,
                         false,
                         {{"service", QVariant::fromValue(this)}},
                         false,
                         QUrl("qrc:/qt/qml/EchoMusic/Favorites/FavoritesRouteLoading.qml")});
}
} // namespace EchoMusic
