#pragma once
#include "ApiClient.h"
#include "FavoriteClassifications.h"
#include "SnapshotRefresh.h"
#include "RouteController.h"
#include "SocialUserModel.h"
#include "SongCatalogActions.h"
#include "PlaylistOrderModel.h"
#include "SongCatalogModel.h"
#include "SongMetadataService.h"
#include "UserPlaylistModel.h"
#include <QHash>
#include <QPointer>
#include <QJsonArray>
#include <optional>
namespace EchoMusic
{
class PlaybackService;
class FavoritesServiceTestAccess;
/// Favorites presentation: project shared liked songs in global server order,
/// split followed singers and users by singerid / iden_type, project favorite
/// albums from library rows with source_code == 2, and retain collected videos.
class FavoritesService final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by the application")
    Q_PROPERTY(EchoMusic::FavoriteClassifications *classifications READ classifications CONSTANT)
    Q_PROPERTY(int favoriteCount READ favoriteCount NOTIFY changed)
    Q_PROPERTY(EchoMusic::SongCatalogModel *songs READ songs CONSTANT)
    Q_PROPERTY(EchoMusic::SongCatalogActions *actions READ actions CONSTANT)
    Q_PROPERTY(EchoMusic::SocialUserModel *singers READ singers CONSTANT)
    Q_PROPERTY(EchoMusic::SocialUserModel *users READ users CONSTANT)
    Q_PROPERTY(EchoMusic::SongCatalogModel *audiobooks READ audiobooks CONSTANT)
    Q_PROPERTY(EchoMusic::SongCatalogModel *albums READ albums CONSTANT)
    Q_PROPERTY(EchoMusic::SongCatalogModel *videos READ videos CONSTANT)
    Q_PROPERTY(EchoMusic::PlaybackService *playback READ playback CONSTANT)
    Q_PROPERTY(EchoMusic::PlaylistOrderModel *order READ order CONSTANT)
    Q_PROPERTY(int cardSort READ cardSort WRITE setCardSort NOTIFY changed)
    Q_PROPERTY(QString userQuery READ userQuery WRITE setUserQuery NOTIFY changed)
    Q_PROPERTY(bool cardBusy READ cardBusy NOTIFY changed)
    Q_PROPERTY(EchoMusic::SongCatalogModel *batchCards READ batchCards CONSTANT)
    Q_PROPERTY(int tab READ tab NOTIFY changed)
    Q_PROPERTY(bool canAdjustSongOrder READ canAdjustSongOrder NOTIFY changed)
    Q_PROPERTY(bool canRemoveSongs READ canRemoveSongs NOTIFY changed)
    Q_PROPERTY(bool removeBusy READ removeBusy NOTIFY changed)
    Q_PROPERTY(quint64 likedListId READ likedListId NOTIFY changed)
    Q_PROPERTY(QString likedTitle READ likedTitle NOTIFY changed)
    Q_PROPERTY(QString coverUrl READ coverUrl NOTIFY changed)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY changed)
    Q_PROPERTY(bool hasMore READ hasMore NOTIFY changed)
    Q_PROPERTY(bool signedIn READ signedIn NOTIFY changed)
    Q_PROPERTY(QString singerQuery READ singerQuery NOTIFY changed)
    Q_PROPERTY(bool albumCountsReady READ albumCountsReady NOTIFY changed)
    Q_PROPERTY(int userTotal READ userTotal NOTIFY changed)
    Q_PROPERTY(quint64 videoTotal READ videoTotal NOTIFY changed)
    Q_PROPERTY(int singerTotal READ singerTotal NOTIFY changed)
public:
    QString singerQuery() const
    {
        return m_singerQuery;
    }
    bool albumCountsReady() const
    {
        return m_albumCountsReady;
    }
    int userTotal() const
    {
        return int(m_followRows.size()) - m_singerTotal;
    }
    quint64 videoTotal() const
    {
        return m_videoTotal ? m_videoTotal : m_videoReceived;
    }
    int singerTotal() const
    {
        return m_singerTotal;
    }
    void attachPlaylistMutations(PlaylistMutationService &mutations);
    /// Explicit UI composition; construction alone does not register pages.
    void registerRoutes(RouteController &router);
    FavoritesService(ApiClient &, PlaybackService &, UserPlaylistModel &, PlaylistOrderModel &,
                     SongMetadataService &, RouteController &, bool networkEnabled,
                     QObject *parent = nullptr);
    ~FavoritesService() override;
    FavoriteClassifications *classifications()
    {
        return &m_classifications;
    }
    int favoriteCount() const
    {
        return int(m_songTotal);
    }
    SongCatalogModel *songs()
    {
        return &m_songs;
    }
    SongCatalogActions *actions()
    {
        return &m_actions;
    }
    SocialUserModel *singers()
    {
        return &m_singers;
    }
    SocialUserModel *users()
    {
        return &m_users;
    }
    PlaylistOrderModel *order()
    {
        return &m_order;
    }
    /// Reordering requires an authenticated owner and a positive cloud list ID.
    bool canAdjustSongOrder() const;
    bool canRemoveSongs() const;
    bool removeBusy() const;
    Q_INVOKABLE bool removeSongs(const QStringList &ids);
    quint64 likedListId() const;
    QString likedTitle() const;
    /// Same manual/automatic account playlist cover as the sidebar and details.
    QString coverUrl() const;
    SongCatalogModel *audiobooks()
    {
        return &m_audiobooks;
    }
    SongCatalogModel *albums()
    {
        return &m_albums;
    }
    SongCatalogModel *videos()
    {
        return &m_videos;
    }
    PlaybackService *playback()
    {
        return &m_playback;
    }
    int tab() const
    {
        return m_tab;
    }
    bool loading() const;
    QString errorMessage() const
    {
        return m_error;
    }
    bool hasMore() const;
    bool signedIn() const
    {
        return m_api.currentAccountUserId() != 0;
    }
    /// Route query tabs are songs, singers, users, albums, videos and audiobooks.
    /// Tab selection is reflected in the route.
    Q_INVOKABLE void selectTab(int tab);
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void loadMore();
    using CardWriter = std::function<quint64(int, quint64, const QJsonObject &)>;
    void setCardWriter(CardWriter writer)
    {
        m_cardWriter = std::move(writer);
    }
    int cardSort() const
    {
        return m_sorts.value(m_tab);
    }
    void setCardSort(int sort);
    QString userQuery() const
    {
        return m_userQuery;
    }
    void setUserQuery(const QString &query);
    SongCatalogModel *batchCards()
    {
        return &m_batchCards;
    }
    bool cardBusy() const
    {
        return m_batchTab != 0;
    }
    Q_INVOKABLE bool prepareCards();
    Q_INVOKABLE void discardCards();
    Q_INVOKABLE bool removeCards(const QStringList &ids);
    Q_INVOKABLE int playingCard() const;
    Q_INVOKABLE void setSingerQuery(const QString &query);
    void invalidateVideos(const QString &id = {}, bool collected = false);
    void invalidateFollow();
    void shutdown();

signals:
    void notice(const QString &message, bool warning);
    void changed();

private:
    friend class FavoritesServiceTestAccess;
    enum class PendingKind
    {
        Follow,
        Video
    };
    struct Pending
    {
        PendingKind kind;
        quint64 session;
    };
    struct MetadataPending
    {
        quint64 session, generation;
    };
    void completeSongs(const QJsonArray &entries);
    void resumeMetadata();
    void cancelMetadata();
    void acceptMetadata(quint64 ticket, const QJsonArray &presentations);
    void publishCover();
    void activate(RouteContext *context);
    void reset();
    void loadTab();
    void requestFollow();
    void requestLikedSongs();
    void syncLikedSongs();
    void projectSongs(bool preserveSelection);
    QMetaObject::Connection m_mutationStateConnection;
    QPointer<PlaylistMutationService> m_mutations;
    quint64 m_removeSession = 0;
    void requestVideos();
    void projectAlbums();
    void projectVideos();
    QJsonArray sortedCards(const QJsonArray &rows, int tab) const;
    QJsonArray cardRows() const;
    void continueBatch();
    void finishCard(bool success);
    void resetCards();
    QHash<int, int> m_sorts;
    QString m_userQuery;
    SongCatalogModel m_batchCards;
    CardWriter m_cardWriter;
    QHash<QString, QJsonObject> m_followFacts;
    QHash<QString, ApiClient::CloudPlaylistId> m_albumTargets;
    QStringList m_batchRemaining;
    int m_batchTab = 0, m_batchErrors = 0, m_batchTotal = 0, m_preparedTab = 0;
    quint64 m_batchSession = 0, m_cardRequest = 0;
    bool m_waitAlbum = false;
    void projectFollow(const QJsonArray &warmRows = {});
    bool hasPending(PendingKind kind) const;
    void cancelAll();
    void accept(quint64 id, const QByteArray &bytes);
    void fail(quint64 id, const QByteArray &bytes);
    static const QStringList &tabs();
    ApiClient &m_api;
    PlaybackService &m_playback;
    UserPlaylistModel &m_library;
    PlaylistOrderModel &m_order;
    SongMetadataService &m_metadata;
    RouteController &m_router;
    SongCatalogModel m_songs, m_albums, m_audiobooks, m_videos;
    QHash<QString, int> m_categories;
    QStringList m_categoryBatch;
    bool m_albumCountsReady = false;
    quint64 m_categoryRequest = 0;
    void cancelCategories();
    FavoriteClassifications m_classifications;
    SongCatalogActions m_actions;
    std::unique_ptr<JsonRecordStore> m_followStore;
    JsonRecordStore::Snapshot m_followSource;
    SocialUserModel m_singers, m_users;
    QHash<quint64, Pending> m_pending;
    QHash<quint64, MetadataPending> m_metadataRequests;
    QSet<QString> m_metadataScheduled;
    quint64 m_songGeneration = 0;
    std::optional<quint64> m_songRevision;
    bool m_songCoverConsistent = true;
    SnapshotRefresh m_videoRefresh, m_followRefresh;
    SnapshotRefresh::Token m_videoToken = 0, m_followToken = 0;
    QJsonArray m_videoRows;
    QJsonArray m_followRows;
    QPointer<QObject> m_coverRead;
    QJsonArray m_songRows;
    QString m_singerQuery;
    quint64 m_likedId = 0, m_songTotal = 0, m_songReceived = 0;
    bool m_songHasMore = false;
    quint64 m_songSnapshotGeneration = 0;
    quint64 m_videoTotal = 0, m_videoReceived = 0;
    int m_tab = 0, m_singerTotal = 0;
    QString m_instance, m_error;
    bool m_network = false, m_active = false, m_closed = false;
    bool m_likedLoaded = false, m_followLoaded = false, m_videosLoaded = false;
    bool m_videoExhausted = false;
};
} // namespace EchoMusic
