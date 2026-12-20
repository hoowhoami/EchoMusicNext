#pragma once
#include "ApiClient.h"
#include "SongCatalogActions.h"
#include "SongCatalogModel.h"
#include "SnapshotRefresh.h"
#include "RouteController.h"

namespace EchoMusic
{
/// One route-owned supplementary tab. The two lists have independent SQL
/// sources, queue identities, pagination cursors and accepted selections.
class ArtistSection final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by ArtistDetailContext")
    Q_PROPERTY(EchoMusic::SongCatalogModel *songs READ songs CONSTANT)
    Q_PROPERTY(EchoMusic::SongCatalogActions *actions READ actions CONSTANT)
    Q_PROPERTY(QVariantMap facts READ facts NOTIFY changed)
    Q_PROPERTY(QVariantList words READ words NOTIFY wordsChanged)
    Q_PROPERTY(int wordIndex READ wordIndex NOTIFY changed)
    Q_PROPERTY(bool signedIn READ signedIn NOTIFY changed)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(bool hasMore READ hasMore NOTIFY changed)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY changed)
public:
    enum class Tab
    {
        Profile,
        Words,
        Memory
    };
    ArtistSection(Tab, ApiClient &, PlaybackService &, RouteContext &, bool network, QObject *);
    ~ArtistSection() override;
    SongCatalogModel *songs() const
    {
        return m_songs;
    }
    SongCatalogActions *actions() const
    {
        return m_actions;
    }
    QVariantMap facts() const
    {
        return m_facts;
    }
    QVariantList words() const
    {
        return m_words;
    }
    int wordIndex() const
    {
        return m_word;
    }
    bool signedIn() const
    {
        return m_api.currentAccountUserId() > 0;
    }
    bool loading() const
    {
        return !m_pending.isEmpty();
    }
    bool hasMore() const
    {
        return m_more && m_songs && m_songs->storageReady();
    }
    QString errorMessage() const
    {
        return m_error;
    }
    Q_INVOKABLE void selectWord(int index);
    Q_INVOKABLE void more();
    Q_INVOKABLE void retry();
    Q_INVOKABLE void setDialogVisible(bool visible);
    void shutdown();
signals:
    void changed();
    void wordsChanged();

private:
    friend class ArtistDetailContextTestAccess;
    enum Kind
    {
        Info,
        Author,
        Words,
        Tracks
    };
    void activate();
    void clearFeed();
    void cancel();
    void start(quint64, Kind);
    void publishTracks(const QJsonArray &);
    void finish(quint64, const QByteArray &, bool failed);
    bool active() const;
    const Tab m_tab;
    ApiClient &m_api;
    RouteContext &m_route;
    SongCatalogModel *m_songs = nullptr;
    SongCatalogActions *m_actions = nullptr;
    SnapshotRefresh m_publication;
    SnapshotRefresh::Token m_token = 0;
    QHash<quint64, Kind> m_pending;
    quint64 m_session = 0;
    QVariantMap m_facts;
    QVariantList m_words;
    QString m_error;
    int m_word = -1;
    quint32 m_page = 1;
    bool m_dialogVisible = false;
    bool m_network, m_infoLoaded = false, m_authorLoaded = false, m_wordsLoaded = false,
                    m_more = false;
};
} // namespace EchoMusic
