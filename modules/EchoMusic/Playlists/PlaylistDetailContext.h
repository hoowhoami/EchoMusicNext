#pragma once
#include "SnapshotRefresh.h"
#include "LibraryCollectionService.h"
#include "ApiClient.h"
#include "CommentsController.h"
#include "SongCatalogActions.h"
#include "SongCatalogModel.h"
#include "UserPlaylistModel.h"
#include "PlaylistMutationService.h"
#include "RouteController.h"
#include "SongMetadataService.h"
#include "SongSourceCache.h"
#include <QJsonArray>
#include <QJsonObject>
#include <QMap>
#include <memory>
namespace EchoMusic
{
class PlaylistDetailContextTestAccess;
/// Shared playlist loading for a route or a single background playback intent.
/// Route eviction or completion of the intent releases requests and its model.
class PlaylistDetailContext final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by the playlist service")
    Q_PROPERTY(EchoMusic::CommentsController *comments READ comments CONSTANT)
    Q_PROPERTY(EchoMusic::SongCatalogModel *songs READ songs CONSTANT)
    Q_PROPERTY(EchoMusic::SongCatalogActions *actions READ actions CONSTANT)
    Q_PROPERTY(EchoMusic::PlaybackService *playback READ playback CONSTANT)
    Q_PROPERTY(QVariantMap detail READ detail NOTIFY changed)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(bool complete READ complete NOTIFY changed)
    Q_PROPERTY(bool owned READ owned NOTIFY changed)
    Q_PROPERTY(bool removeBusy READ removeBusy NOTIFY changed)
    Q_PROPERTY(quint64 editListId READ editListId NOTIFY changed)
    Q_PROPERTY(quint64 orderListId READ orderListId NOTIFY changed)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY changed)
    Q_PROPERTY(quint64 total READ total NOTIFY changed)
    Q_PROPERTY(quint64 filteredInvalidCount READ filteredInvalidCount NOTIFY changed)
    Q_PROPERTY(bool collectionAvailable READ collectionAvailable NOTIFY changed)
    Q_PROPERTY(bool collected READ collected NOTIFY changed)
    Q_PROPERTY(bool collectionBusy READ collectionBusy NOTIFY changed)
public:
    bool collectionAvailable() const
    {
        return m_collections && m_collections->available(false, m_detail);
    }
    bool collected() const
    {
        return m_collections && m_collections->collected(false, m_detail);
    }
    bool collectionBusy() const
    {
        return !m_collections || m_collections->busy();
    }
    void attachCollections(LibraryCollectionService &service)
    {
        m_collections = &service;
        connect(&service, &LibraryCollectionService::changed, this,
                &PlaylistDetailContext::changed);
    }
    Q_INVOKABLE void toggleCollection()
    {
        if (m_collections && active())
            m_collections->toggle(false, m_detail);
    }
    PlaylistDetailContext(ApiClient &, PlaybackService &, UserPlaylistModel &,
                          PlaylistMutationService &, SongMetadataService &, RouteContext &,
                          bool networkEnabled, CommentAuthorService *authors = nullptr,
                          const SnapshotRefresh *previousPublication = nullptr);
    PlaylistDetailContext(ApiClient &, PlaybackService &, UserPlaylistModel &,
                          PlaylistMutationService &, SongMetadataService &,
                          const QString &resourceId, bool networkEnabled, QObject *parent,
                          const SnapshotRefresh *previousPublication = nullptr);
    ~PlaylistDetailContext() override;
    SongCatalogModel *songs()
    {
        return &m_songs;
    }
    SongCatalogActions *actions()
    {
        return &m_actions;
    }
    PlaybackService *playback()
    {
        return &m_playback;
    }
    QVariantMap detail() const
    {
        if (m_detail.isEmpty())
            return {};
        auto value = m_detail.toVariantMap();
        const auto metadata = m_library.metadataFor(m_detail["global_id"].toString());
        for (auto it = metadata.begin(); it != metadata.end(); ++it)
            value[it.key()] = it.value().toVariant();
        value["cover_url"] =
            m_library.coverFor(m_detail["global_id"].toString(), value["cover_url"].toString());
        return value;
    }
    bool loading() const;
    bool complete() const
    {
        return m_complete;
    }
    bool owned() const
    {
        return m_cloud.has_value();
    }
    bool removeBusy() const
    {
        return m_mutations.state() != PlaylistMutationService::State::Ready;
    }
    /// Resolve the current account's writable listid from its canonical library.
    /// A public collection ID or the creator's listid is never a write target.
    quint64 orderListId() const;
    quint64 editListId() const;
    QString errorMessage() const
    {
        return m_error;
    }
    quint64 total() const
    {
        return m_total;
    }
    quint64 filteredInvalidCount() const
    {
        return m_filteredInvalidCount;
    }
    CommentsController *comments()
    {
        return m_comments.get();
    }
    Q_INVOKABLE void activateComments();
    Q_INVOKABLE void reload();
    /// 右键菜单「从歌单删除」：仅所有权云歌单，file_id 走共享单写者。
    Q_INVOKABLE bool removeSong(const QString &id);
    Q_INVOKABLE bool removeSongs(const QStringList &ids);
    void shutdown();
signals:
    void notice(const QString &message, bool warning);
    void changed();

private:
    friend class PlaylistDetailContextTestAccess;
    friend class PlaylistDetailService;
    PlaylistDetailContext(ApiClient &, PlaybackService &, UserPlaylistModel &,
                          PlaylistMutationService &, SongMetadataService &, RouteContext *,
                          const QString &resourceId, bool networkEnabled, QObject *parent,
                          CommentAuthorService *, const SnapshotRefresh * = nullptr);
    bool active() const
    {
        return !m_closed && (!m_route || m_route->active());
    }
    struct Pending
    {
        quint32 page;
        quint64 session, generation;
    };
    void cancel();
    void cancelPageRequests();
    void activate();
    void resolveSource();
    bool usesFavoriteSongs() const;
    void syncFavoriteSongs();
    void requestPage(quint32 page);
    void accept(quint64 id, const QByteArray &bytes);
    void fail(quint64 id, const QByteArray &bytes);
    void failMessage(const QString &message);
    void consumeBatch();
    void consumeStoredBatch();
    void enrichStoredEntries();
    void publishStoredCover();
    void acceptMembershipRows();
    void removeAcknowledgedFiles(quint64, const QList<quint64> &, quint64);
    void clearStoredRows();
    void applyTrackReadback(const QJsonObject &snapshot, quint64 session);
    QJsonObject m_pendingTrackReadback;
    SnapshotRefresh m_publication;
    SnapshotRefresh::Token m_publishToken = 0;
    QHash<quint64, QString> m_fileRows;
    QHash<quint64, quint64> m_recordFiles;
    quint64 m_snapshotCloudId = 0;
    QJsonArray m_refreshSongs;
    bool m_reconcilingTracks = false;
    bool m_refreshFavoriteSongs = true;
    quint64 m_removeSession = 0;
    void completePage(const QJsonArray &songs);
    void publishCover();
    /// Fill presentation facts stripped by the provider (cloud playlist entries
    /// only keep title + hash) from the cloud file index, matched by hash.
    bool enrichEntry(QJsonObject &entry, std::optional<QJsonObject> known = {});
    bool enrichCloudEntries();
    /// Merge corrected playing-file facts into one playlist entry; appends the
    /// matching presentation when projected is given.
    bool applyFactsToEntry(QJsonObject &entry, const QJsonObject &facts,
                           QJsonArray *projected = nullptr);
    /// Corrected playing-file tags refresh the matching cloud playlist entry.
    void applyPlaybackFacts(const QJsonObject &facts);
    LibraryCollectionService *m_collections = nullptr;
    ApiClient &m_api;
    PlaybackService &m_playback;
    UserPlaylistModel &m_library;
    SongMetadataService &m_metadata;
    PlaylistMutationService &m_mutations;
    RouteContext *const m_route;
    const QString m_resourceId;
    SongCatalogModel m_songs;
    SongCatalogActions m_actions;
    std::unique_ptr<SongSourceCache> m_sourceCache;
    QList<SongDatasetStore::CachedRow> m_cachedRows;
    QHash<QString, SongDatasetStore::CachedRow> m_sourceRows;
    QSet<QString> m_sparseIds, m_hintAttempted;
    QPointer<QObject> m_sourceRead, m_hintRead, m_coverRead;
    quint64 m_sourceEpoch = 0;
    bool m_storingPage = false, m_enriching = false;
    std::unique_ptr<CommentsController> m_comments;
    QHash<quint64, Pending> m_requests;
    QMap<quint32, QJsonObject> m_pages;
    QMap<quint32, QString> m_pageErrors;
    QJsonObject m_detail;
    QList<QJsonObject> m_cloudEntries;
    QSet<QString> m_cloudEntryIds;
    QHash<QString, int> m_cloudEntryRows;
    QHash<quint64, Pending> m_metadataRequests;
    quint64 m_received = 0;
    quint64 m_filteredInvalidCount = 0;
    QString m_error, m_publicId;
    std::optional<ApiClient::CloudPlaylistId> m_cloud;
    quint64 m_generation = 0, m_total = 0;
    std::optional<quint64> m_revision;
    bool m_revisionsKnown = true;
    quint32 m_nextPage = 1, m_pageSize = 200;
    bool m_complete = false, m_resolving = false, m_closed = false, m_network;
};
} // namespace EchoMusic
