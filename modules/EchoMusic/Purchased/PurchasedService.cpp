#include "PurchasedService.h"
#include "PlaybackService.h"
#include "SongMetadataService.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QQmlEngine>
#include <utility>
namespace EchoMusic
{
PurchasedService::PurchasedService(ApiClient &api, PlaybackService &playback,
                                   RouteController &router, bool network, QObject *parent)
    : QObject(parent), m_api(api), m_playback(playback), m_router(router),
      m_actions(m_songs, playback, this), m_network(network)
{
    m_songs.enableSessionStorage();
    if (auto *metadata = playback.metadata())
        if (auto *database = metadata->sessionDatabase())
            m_refreshCache = std::make_unique<SongSourceCache>(*database, this);
    connect(&m_songs, &SongCatalogModel::cacheInvalidated, this, [this] {
        if (m_closed)
            return;
        cancelAll();
        m_songPage = 0;
        m_songReceived = m_songTotal = 0;
        m_songExhausted = false;
        m_songError.clear();
        m_songs.replaceSongs({});
        if (m_active)
            loadTab();
    });
    connect(this, &PurchasedService::changed, this, [this] {
        if (m_songExhausted || !m_songError.isEmpty())
            m_songs.finishCacheRecovery();
    });
    connect(&m_songs, &SongCatalogModel::storageReadyChanged, this,
            &PurchasedService::continueSongs);
    connect(&m_songs, &SongCatalogModel::storageFailed, this, [this](const QString &message) {
        m_songError = message;
        emit changed();
    });
    QQmlEngine::setObjectOwnership(this, QQmlEngine::CppOwnership);
    m_actions.setQueueContext(tr("已购音乐"), "queue:purchased");
    connect(&router, &RouteController::pageActivated, this, &PurchasedService::activate);
    connect(&api, &ApiClient::succeeded, this, &PurchasedService::accept);
    connect(&api, &ApiClient::failed, this,
            [this](quint64 id, int, const QByteArray &bytes) { fail(id, bytes); });
    connect(&api, &ApiClient::sessionChanged, this, &PurchasedService::reset);
    connect(&api, &ApiClient::closed, this, &PurchasedService::shutdown);
}
PurchasedService::~PurchasedService()
{
    shutdown();
}
const QStringList &PurchasedService::tabs()
{
    static const QStringList value{"songs", "albums"};
    return value;
}
bool PurchasedService::hasPending(PendingKind kind) const
{
    for (const auto &pending : m_pending)
        if (pending.kind == kind)
            return true;
    return false;
}
bool PurchasedService::hasMore() const
{
    if (m_tab == 0)
        return m_songPage > 0 && !m_songExhausted;
    return m_albumPage > 0 && !m_albumExhausted;
}
void PurchasedService::selectTab(int tab)
{
    if (!m_active || tab < 0 || tab >= tabs().size() || !m_router.current())
        return;
    auto query = m_router.current()->query();
    query["tab"] = tabs().at(tab);
    m_router.replaceQuery(query);
}
void PurchasedService::activate(RouteContext *context)
{
    m_songs.setMetadataActive(!m_closed && m_network && context && context->name() == "purchased");
    if (m_closed)
        return;
    if (!context || context->name() != "purchased") {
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
    if (replaced)
        refresh();
    else
        loadTab();
    emit changed();
}
void PurchasedService::loadTab()
{
    if (!m_active || !m_network || m_closed || !m_api.currentAccountUserId())
        return;
    // Load both containers on account changes so both tab totals are available
    // before the user switches tabs.
    if (!m_songPage && !m_songExhausted && m_songError.isEmpty())
        request(PendingKind::Songs, 1);
    else if (m_songPage)
        continueSongs();
    if (!m_albumPage && !m_albumExhausted && m_albumError.isEmpty())
        request(PendingKind::Albums, 1);
}
void PurchasedService::continueSongs()
{
    if (m_closed || !m_active || !m_network || m_songExhausted || !m_songError.isEmpty() ||
        songsLoading() || !m_api.currentAccountUserId() || !m_songs.storageReady())
        return;
    m_songContinuationQueued = true;
    const auto generation = m_generation, session = m_api.sessionRevision();
    const auto page = m_songPage;
    QMetaObject::invokeMethod(
        this,
        [this, generation, session, page] {
            if (generation != m_generation)
                return;
            m_songContinuationQueued = false;
            if (!m_closed && m_active && m_network && session == m_api.sessionRevision() &&
                page == m_songPage && !m_songExhausted && m_songError.isEmpty() &&
                !hasPending(PendingKind::Songs) && m_songs.storageReady())
                request(PendingKind::Songs, page + 1);
        },
        Qt::QueuedConnection);
}
void PurchasedService::request(PendingKind kind, quint32 page)
{
    if (hasPending(kind) || (kind == PendingKind::Songs && !m_songs.storageReady()))
        return;
    if (page == 1) {
        if (kind == PendingKind::Songs) {
            m_songToken =
                m_songRefresh
                    .begin(m_api.sessionRevision(), "purchased:songs", m_songs.totalCount() > 0)
                    .token;
            m_refreshingSongs = m_songs.totalCount() > 0;
        } else
            m_albumToken =
                m_albumRefresh
                    .begin(m_api.sessionRevision(), "purchased:albums", m_albums.totalCount() > 0)
                    .token;
    }
    const auto request = kind == PendingKind::Songs ? m_api.purchasedSongs(page, 30)
                                                    : m_api.purchasedAlbums(page, 30);
    auto &error = kind == PendingKind::Songs ? m_songError : m_albumError;
    if (!request) {
        error = tr("已购音乐加载失败");
        emit changed();
        return;
    }
    m_pending.insert(request, {kind, m_api.sessionRevision(), page});
    error.clear();
    emit changed();
}
void PurchasedService::refresh()
{
    if (m_closed)
        return;
    if (m_pendingSongNumber && !m_storingSongs) {
        storeSongPage();
        return;
    }
    cancelAll();
    m_songToken =
        m_songRefresh.begin(m_api.sessionRevision(), "purchased:songs", m_songs.totalCount() > 0)
            .token;
    // The existing accepted model establishes the first binding as well.
    m_refreshingSongs = m_songs.totalCount() > 0;
    m_albumToken =
        m_albumRefresh.begin(m_api.sessionRevision(), "purchased:albums", m_albums.totalCount() > 0)
            .token;
    m_songPage = m_albumPage = 0;
    m_songReceived = m_albumReceived = 0;
    m_albumRows = {};
    m_songExhausted = m_albumExhausted = false;
    m_songError.clear();
    m_albumError.clear();
    if (m_active)
        loadTab();
    emit changed();
}
void PurchasedService::loadMore()
{
    if (m_closed || !m_active || !m_network || !m_api.currentAccountUserId())
        return;
    const auto kind = m_tab == 0 ? PendingKind::Songs : PendingKind::Albums;
    if (kind == PendingKind::Songs && m_pendingSongNumber) {
        if (!m_storingSongs)
            storeSongPage();
        return;
    }
    if (kind == PendingKind::Songs && m_songs.retryStorage()) {
        m_songError.clear();
        continueSongs();
        emit changed();
        return;
    }
    const auto previous = m_tab == 0 ? m_songPage : m_albumPage;
    if (hasPending(kind) || (m_tab == 0 && m_songContinuationQueued) ||
        (previous > 0 && !hasMore()))
        return;
    const auto page = m_tab == 0 ? m_songPage + 1 : m_albumPage + 1;
    request(kind, page);
}
void PurchasedService::cancelAll()
{
    ++m_generation;
    delete m_songWrite.data();
    m_storingSongs = false;
    m_pendingSongPage = {};
    m_pendingSongNumber = 0;
    m_refreshRows.clear();
    m_refreshSongs = {};
    m_songRefresh.cancel();
    m_albumRefresh.cancel();
    if (m_refreshingSongs) {
        m_songPage = 0;
        m_songReceived = 0;
        m_songExhausted = false;
    }
    m_songContinuationQueued = false;
    for (const auto id : m_pending.keys()) {
        m_pending.remove(id);
        m_api.cancel(id);
    }
}
void PurchasedService::reset()
{
    m_songs.finishCacheRecovery();
    cancelAll();
    m_refreshingSongs = false;
    m_songRefresh.reset();
    m_albumRefresh.reset();
    m_songPage = m_albumPage = 0;
    m_songReceived = m_albumReceived = 0;
    m_songTotal = m_albumTotal = 0;
    m_albumRows = {};
    m_songs.replaceSongs({});
    m_albums.replaceCards({});
    m_songExhausted = m_albumExhausted = false;
    m_songError.clear();
    m_albumError.clear();
    if (m_active && m_router.current() && m_router.current()->name() == "purchased")
        loadTab();
    emit changed();
}
void PurchasedService::accept(quint64 id, const QByteArray &bytes)
{
    if (!m_pending.contains(id))
        return;
    const auto pending = m_pending.take(id);
    const auto generation = m_generation;
    if (m_closed || pending.session != m_api.sessionRevision())
        return;
    // These operations return Page<T> directly. Cloud/video responses have an
    // enclosing page object; applying that different contract loses all rows.
    const auto page = QJsonDocument::fromJson(bytes).object();
    const auto items = page.value("items").toArray();
    const auto total = page.value("total").isDouble()
                           ? quint64(qMax<qint64>(0, page.value("total").toInteger()))
                           : quint64(0);
    if (pending.kind == PendingKind::Songs) {
        if (m_refreshingSongs && m_refreshCache) {
            m_pendingSongPage = page;
            m_pendingSongNumber = pending.page;
            storeSongPage();
            return;
        }
        acceptSongPage(page, pending.page);
        return;
    } else {
        for (const auto &value : items) {
            const auto album = value.toObject();
            QStringList names;
            for (const auto &artist : album.value("artists").toArray()) {
                const auto name = artist.toObject().value("name").toString();
                if (!name.isEmpty())
                    names.append(name);
            }
            m_albumRows.append(QJsonObject{{"id", album.value("id")},
                                           {"title", album.value("title")},
                                           {"creator", names.join(" / ")},
                                           {"cover_url", album.value("cover_url")},
                                           {"song_count", album.value("song_count")}});
        }
        const QPointer<PurchasedService> guard(this);
        if (pending.page == 1)
            m_albumRefresh.publish(
                m_albumToken, m_albumRows, true, {},
                [](const auto &row) { return row.toObject().value("id").toVariant().toString(); },
                [this](auto rows) { m_albums.replaceCards(rows); });
        else
            m_albums.replaceCards(m_albumRows);
        if (!guard || m_closed || generation != m_generation ||
            pending.session != m_api.sessionRevision())
            return;
        m_albumTotal = total;
        m_albumReceived += quint64(items.size());
        m_albumPage = pending.page;
        m_albumExhausted =
            items.isEmpty() ||
            (page.value("total").isDouble() ? m_albumReceived >= total : items.size() < 30);
        m_albumError.clear();
    }
    emit changed();
}
void PurchasedService::storeSongPage()
{
    if (!m_refreshCache || !m_pendingSongNumber || m_storingSongs || m_closed)
        return;
    auto *reader = new QObject(this);
    m_songWrite = reader;
    m_storingSongs = true;
    m_songError.clear();
    const auto generation = m_generation;
    const QPointer<QObject> request(reader);
    m_refreshCache->cache(m_pendingSongPage.value("items").toArray(), reader,
                          [this, request, generation](auto rows, auto error) {
                              if (!request)
                                  return;
                              request->deleteLater();
                              if (m_closed || generation != m_generation || m_songWrite != request)
                                  return;
                              m_songWrite = nullptr;
                              m_storingSongs = false;
                              if (!error.isEmpty()) {
                                  m_songError = error;
                                  emit changed();
                                  return;
                              }
                              m_refreshRows.append(rows);
                              const auto page = std::exchange(m_pendingSongPage, {});
                              const auto number = std::exchange(m_pendingSongNumber, 0);
                              acceptSongPage(page, number);
                          });
    emit changed();
}
void PurchasedService::acceptSongPage(const QJsonObject &page, quint32 number)
{
    const auto items = page.value("items").toArray();
    const auto total = quint64(qMax<qint64>(0, page.value("total").toInteger()));
    m_songReceived += quint64(items.size());
    m_songPage = number;
    m_songExhausted = items.isEmpty() || (page.value("total").isDouble() ? m_songReceived >= total
                                                                         : items.size() < 30);
    m_songError.clear();
    const QPointer<PurchasedService> guard(this);
    const auto generation = m_generation;
    if (m_refreshingSongs) {
        if (!m_refreshCache)
            for (const auto &item : items)
                m_refreshSongs.append(item);
        if (m_songExhausted) {
            m_refreshingSongs = false;
            m_songTotal = total;
            if (m_refreshCache)
                m_songRefresh.publish(
                    m_songToken, m_refreshRows, true, {},
                    [](const auto &row) { return row.reference.id; },
                    [this](auto rows) { m_songs.replaceCachedRows(rows, true); });
            else
                m_songRefresh.publish(
                    m_songToken, m_refreshSongs, true, {},
                    [](const auto &row) { return row.toObject().value("id").toString(); },
                    [this](auto rows) { m_songs.replaceSongs(rows, true); });
            if (!guard || generation != m_generation)
                return;
            m_refreshRows.clear();
            m_refreshSongs = {};
        }
    } else {
        m_songTotal = total;
        m_songs.appendSongs(items);
    }
    if (!guard || generation != m_generation)
        return;
    continueSongs();
    emit changed();
}
void PurchasedService::fail(quint64 id, const QByteArray &bytes)
{
    if (!m_pending.contains(id))
        return;
    const auto pending = m_pending.take(id);
    if (m_closed || pending.session != m_api.sessionRevision())
        return;
    auto &messageForTab = pending.kind == PendingKind::Songs ? m_songError : m_albumError;
    messageForTab = ApiClient::errorMessage(bytes, tr("已购音乐加载失败"));
    emit changed();
}
void PurchasedService::shutdown()
{
    m_songs.setMetadataActive(false);
    if (m_closed)
        return;
    m_closed = true;
    cancelAll();
    emit changed();
}
} // namespace EchoMusic

namespace EchoMusic
{
void PurchasedService::registerRoutes(RouteController &router)
{
    router.registerPage({"purchased",
                         "/main/purchased",
                         QUrl("qrc:/qt/qml/EchoMusic/Purchased/PurchasedPage.qml"),
                         {"tab"},
                         true,
                         true,
                         false,
                         {{"service", QVariant::fromValue(this)}},
                         false,
                         QUrl("qrc:/qt/qml/EchoMusic/Purchased/PurchasedRouteLoading.qml")});
}
} // namespace EchoMusic
