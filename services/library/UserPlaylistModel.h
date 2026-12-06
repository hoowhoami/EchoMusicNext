#pragma once
#include "SnapshotRefresh.h"
#include "ApiClient.h"
#include <QAbstractListModel>
#include <QJsonArray>
#include <QList>
#include <QSet>
#include <QPointer>
#include "StorageService.h"
#include <memory>

namespace EchoMusic
{
class UserPlaylistModelTestAccess;
class FavoriteSongIndex;
/// GUI-owned canonical library model. No upstream fields or account credentials
/// reach delegates; pagination and version checks belong to this single owner.
class UserPlaylistModel final : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(State state READ state NOTIFY changed)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY changed)
    Q_PROPERTY(quint64 totalCount READ totalCount NOTIFY changed)
    Q_PROPERTY(QVariant totalRevision READ totalRevision NOTIFY changed)
public:
    enum class State
    {
        SignedOut,
        Idle,
        Loading,
        Ready,
        Error,
        RestartRequired
    };
    Q_ENUM(State)
    enum Role
    {
        CloudListIdRole = Qt::UserRole + 1,
        GlobalIdRole,
        TitleRole,
        DescriptionRole,
        CoverUrlRole,
        SongCountRole,
        KindRole,
        EditableRole,
        PrivateRole,
        RevisionRole,
        SortIndexRole,
        CreatorIdRole,
        CreatorNameRole,
        DefaultKindRole,
        SourceCodeRole,
        CreatorGlobalIdRole,
        TagsRole,
        CreatorListIdRole,
        UpdatedAtRole
    };
    Q_ENUM(Role)
    explicit UserPlaylistModel(ApiClient &api, QObject *parent = nullptr);
    ~UserPlaylistModel() override;
    /// One account-scoped snapshot feeds the favorites page and shared hearts.
    FavoriteSongIndex *favoriteSongs() const
    {
        return m_favoriteSongs.get();
    }
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;
    bool canFetchMore(const QModelIndex &parent) const override;
    void fetchMore(const QModelIndex &parent) override;
    Q_INVOKABLE void reload();
    /// Apply confirmed track-read facts without resetting the directory. A
    /// negative count preserves the previous count when upstream omitted it.
    void applyTrackSnapshot(quint64 cloudListId, quint64 revision, qint64 songCount,
                            quint64 sessionRevision);
    void applyLibrarySnapshot(const QJsonObject &snapshot, quint64 sessionRevision);
    void attachStorage(StorageService &storage);
    QString coverFor(const QString &globalId, const QString &fallback) const;
    /// Account-local editable metadata overlays public collection presentation.
    QJsonObject metadataFor(const QString &globalId) const;
    void publishAutoCover(ApiClient::CloudPlaylistId id, quint64 revision, const QString &cover,
                          quint64 session);
    /// Return the exact account ID/type pair; callers never substitute public ID.
    std::optional<ApiClient::CloudPlaylistId> cloudIdAt(int row) const;
    /// Catalog-local ID for remove/ordering, including collected playlists. This
    /// is distinct from the ownership-restricted cloud track accessor above.
    std::optional<ApiClient::CloudPlaylistId> libraryIdAt(int row) const;
    /// Account default-favorite playlist row shared by player and favorites UI.
    /// Returns -1 when no eligible row exists.
    int likedRow() const;
    /// Shared layout policy for default playlists. Catalog rows and favorite
    /// membership remain available even when destination/sidebar views hide them.
    void setHiddenDefaultKinds(const QSet<quint32> &kinds);
    bool defaultPlaylistVisibleAt(int row) const;
    /// Shared display order: owned defaults first, saved position next, and
    /// canonical source row as the stable tie-breaker. Inputs are catalog rows.
    bool displayLessThan(int left, int right) const;
    /// Choose source from canonical list provenance before sending a request;
    /// never switch routes because a cloud endpoint happened to return empty.
    quint64 requestTracksAt(int row, quint32 page = 1, quint32 pageSize = 30);
    State state() const
    {
        return m_state;
    }
    QString errorMessage() const
    {
        return m_error;
    }
    quint64 totalCount() const
    {
        return m_total;
    }
    QVariant totalRevision() const
    {
        return m_revisionsKnown && m_listRevision ? QVariant::fromValue(*m_listRevision)
                                                  : QVariant{};
    }
    /// Session owning the catalog, also while an ordinary reload has no rows.
    quint64 sessionRevision() const
    {
        return m_api.sessionRevision();
    }
signals:
    void changed();
    void coverChanged(const QString &globalId);
    void defaultPlaylistVisibilityChanged();

private:
    std::unique_ptr<FavoriteSongIndex> m_favoriteSongs;
    friend class UserPlaylistModelTestAccess;
    struct Row
    {
        ApiClient::CloudPlaylistId cloudId;
        QString globalId, creatorGlobalId, title, description, cover, creatorName, tags;
        QString kind = QStringLiteral("owned");
        quint64 songCount = 0, creatorId = 0, creatorListId = 0;
        qint64 updatedAt = 0;
        std::optional<quint64> revision;
        qint64 sortIndex = 0;
        std::optional<quint32> defaultKind;
        quint32 sourceCode = 0;
        bool descriptionPresent = false, tagsPresent = false;
        bool editable = false, isPrivate = false, collected = false, customCover = false;
    };
    static Row readRow(const QJsonObject &item);
    void resetState();
    void finishMutation();
    void succeed(quint64 id, const QByteArray &payload);
    void fail(quint64 id, const QByteArray &payload);
    ApiClient &m_api;
    QPointer<StorageService> m_storage;
    bool m_storageReady = false;
    quint64 m_coverAccount = 0;
    QHash<quint64, StoredPlaylistCover> m_autoCovers;
    QList<Row> m_rows;
    QSet<quint32> m_hiddenDefaultKinds;
    SnapshotRefresh m_refresh;
    SnapshotRefresh::Token m_refreshToken = 0;
    QJsonArray m_refreshItems;
    std::optional<quint64> m_refreshRevision;
    bool m_refreshing = false, m_refreshRevisionsKnown = true;
    State m_state = State::SignedOut;
    QString m_error;
    quint64 m_request = 0, m_sessionRevision = 0, m_total = 0;
    std::optional<quint64> m_listRevision;
    bool m_revisionsKnown = true;
    quint32 m_page = 0;
    static constexpr quint32 PageSize = 30;
    bool m_exhausted = false, m_closed = false, m_mutating = false, m_resetPending = false,
         m_reloadPending = false;
};
} // namespace EchoMusic
