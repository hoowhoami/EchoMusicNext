#include <QQmlEngine>
#include "DiscoveryService.h"
#include "AccountService.h"
#include "PlaybackService.h"
#include "PlaybackLibraryActions.h"
#include "SettingsKeys.h"
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>
#include <utility>
namespace EchoMusic
{
DiscoveryService::DiscoveryService(ApiClient &api, PlaybackService &playback,
                                   AccountService &account, QObject *parent)
    : QObject(parent), m_api(api), m_playback(playback), m_account(account),
      m_styleActions(m_styleSongs, playback, this), m_dailyActions(m_dailySongs, playback, this),
      m_historyActions(m_dailyHistorySongs, playback, this),
      m_rankActions(m_rankSongs, playback, this), m_freeActions(m_freeListen, playback, this),
      m_discoverActions(m_discoverFlow, playback, this)
{
    initializeCards();
    m_discoverFlow.enableSessionStorage();
    for (auto *catalog :
         {&m_styleSongs, &m_dailySongs, &m_dailyHistorySongs, &m_rankSongs, &m_freeListen})
        catalog->enableSessionStorage();
    const QList<QPair<SongCatalogModel *, Part>> recoverable{
        {&m_styleSongs, Style},
        {&m_dailySongs, Daily},
        {&m_dailyHistorySongs, DailyHistorySongs},
        {&m_rankSongs, RankSongs},
        {&m_freeListen, FreeListen}};
    for (const auto &[catalog, part] : recoverable) {
        connect(catalog, &SongCatalogModel::cacheInvalidated, this, [this, catalog, part] {
            if (m_closed)
                return;
            cancel(part);
            m_states[part] = Idle;
            catalog->replaceSongs({});
            request(part);
        });
        connect(this, &DiscoveryService::changed, catalog, [this, catalog, part] {
            if (m_states[part] == Ready || m_states[part] == Error)
                catalog->finishCacheRecovery();
        });
    }
    // QML borrows this application-owned object, including explicit invokable
    // returns. GC and engine teardown must never delete a C++ member/context.
    QQmlEngine::setObjectOwnership(this, QQmlEngine::CppOwnership);

    connect(&api, &ApiClient::succeeded, this, &DiscoveryService::succeeded);
    connect(&api, &ApiClient::failed, this, [this](quint64 id, int, const QByteArray &message) {
        const auto fallback = m_pending.contains(id) && m_pending.value(id).part == DailyMore
                                  ? tr("加载 VIP 推荐失败")
                                  : tr("内容加载失败");
        failed(id, ApiClient::errorMessage(message, fallback));
    });
    connect(&api, &ApiClient::sessionChanged, this, [this] { reset(); });
    connect(&account, &AccountService::changed, this, &DiscoveryService::changed);
    // DiscoverFlow follows the shared playback queue; its active flag and
    // current row are derived from PlaybackService, never duplicated here.
    connect(&playback, &PlaybackService::changed, this, [this] {
        if (m_sceneHandoff && discoverFlowActive() &&
            m_discoverFlow.sourceIndexOf(m_playback.trackId()) >= 0) {
            m_sceneHandoff = false;
            m_discoverFollowQueue = true;
        }
        if (!discoverFlowActive() && m_activePage != "discover-flow")
            cancel(DiscoverFlow);
        bindDiscoverQueue();
        syncDiscoverQueue();
        emit changed();
    });
    connect(playback.discoverQueue(), &DiscoverQueueController::completed, this, [this](bool) {
        if (!m_discoverFollowQueue || !discoverFlowActive())
            return;
        m_discoverAppendWait = false;
        m_states[DiscoverFlow] = Ready;
        syncDiscoverQueue();
        emit changed();
    });
    connect(playback.discoverQueue(), &DiscoverQueueController::notice, this,
            [this](const QString &message) { emit notice(message, 0); });
    if (auto *actions = playback.libraryActions())
        connect(actions, &PlaybackLibraryActions::changed, this, [this] {
            ++m_favoriteRevision;
            emit favoritesChanged();
        });
}
DiscoveryService::~DiscoveryService()
{
    shutdown();
}
QVariantList DiscoveryService::states() const
{
    QVariantList result;
    for (auto state : m_states)
        result.append(int(state));
    return result;
}
QStringList DiscoveryService::errors() const
{
    QStringList result;
    for (const auto &error : m_errors)
        result.append(error);
    return result;
}
SongCatalogActions *DiscoveryService::actions(SongCatalogModel *model)
{
    auto *result = model == &m_styleSongs          ? &m_styleActions
                   : model == &m_dailySongs        ? &m_dailyActions
                   : model == &m_dailyHistorySongs ? &m_historyActions
                   : model == &m_rankSongs         ? &m_rankActions
                   : model == &m_freeListen        ? &m_freeActions
                   : model == &m_discoverFlow      ? &m_discoverActions
                                                   : nullptr;
    if (!result)
        for (auto *card : m_recommendationCards.all())
            if (card->collection() == model)
                return card->actions();
    if (result)
        result->setQueueContext(queueTitle(model), queueKey(model));
    return result;
}
bool DiscoveryService::discoverFlowActive() const
{
    // The discovery queue uses the stable DISCOVER_QUEUE_ID identity.
    return m_playback.sourceKey() == QStringLiteral("queue:home-discover");
}
bool DiscoveryService::isFavorite(SongCatalogModel *model, const QString &id) const
{
    const auto *a = const_cast<DiscoveryService *>(this)->actions(model);
    return a && a->isFavorite(id);
}
void DiscoveryService::toggleFavorite(SongCatalogModel *model, const QString &id)
{
    if (auto *a = actions(model))
        a->toggleFavorite(id);
}
QString DiscoveryService::greeting() const
{
    const auto hour = QTime::currentTime().hour();
    const auto text = hour < 6    ? tr("凌晨好")
                      : hour < 9  ? tr("早上好")
                      : hour < 12 ? tr("上午好")
                      : hour < 14 ? tr("中午好")
                      : hour < 18 ? tr("下午好")
                                  : tr("晚上好");
    return m_account.userId() && !m_account.nickname().isEmpty()
               ? tr("Hi, %1 %2").arg(m_account.nickname(), text)
               : text;
}
QString DiscoveryService::todayLabel() const
{
    return QString::number(QDate::currentDate().day());
}
int DiscoveryService::state(Part part) const
{
    return part >= 0 && part < PartCount ? m_states[part] : Error;
}
QString DiscoveryService::error(Part part) const
{
    return part >= 0 && part < PartCount ? m_errors[part] : QString();
}
QString DiscoveryService::styleSummary() const
{
    QStringList labels;
    for (const auto &group : m_styleGroups)
        for (const auto &tag : group.toMap()["child"].toList()) {
            const auto entry = tag.toMap();
            if (m_selectedTags.contains(entry["id"].toString()))
                labels.append(entry["name"].toString());
        }
    return labels.isEmpty() ? tr("默认推荐") : labels.join(" / ");
}
QVariantMap DiscoveryService::selectedRank() const
{
    for (const auto &value : m_ranks)
        if (value.toMap()["id"].toULongLong() == m_selectedRank)
            return value.toMap();
    return {};
}
void DiscoveryService::cancel(Part part)
{
    m_publications[part].cancel();
    const auto ids = m_pending.keys();
    bool retired = false;
    for (auto id : ids)
        if (m_pending.value(id).part == part) {
            m_pending.remove(id);
            m_api.cancel(id);
            retired = true;
        }
    if (part == DiscoverFlow && retired) {
        m_playback.discoverQueue()->unbindFeed(this);
        bindDiscoverQueue();
    }
    if (m_states[part] == Loading)
        m_states[part] = Idle;
}
void DiscoveryService::cancelAll()
{
    for (int i = 0; i < PartCount; ++i)
        cancel(Part(i));
}
void DiscoveryService::shutdown()
{
    for (auto *model : {&m_styleSongs, &m_dailySongs, &m_dailyHistorySongs, &m_rankSongs,
                        &m_freeListen, &m_discoverFlow})
        model->setMetadataActive(false);
    if (m_closed)
        return;
    m_closed = true;
    syncFmPreview();
    for (auto *feed : m_feeds)
        feed->shutdown();
    cancelAll();
    cancelCardRequests();
    m_playback.discoverQueue()->unbindFeed(this);
    if (m_sceneRequest)
        m_api.cancel(std::exchange(m_sceneRequest, 0));
    disconnect(&m_api, nullptr, this, nullptr);
}
void DiscoveryService::reset()
{
    for (auto *catalog :
         {&m_styleSongs, &m_dailySongs, &m_dailyHistorySongs, &m_rankSongs, &m_freeListen})
        catalog->finishCacheRecovery();
    if (m_closed)
        return;
    if (m_sceneRequest)
        m_api.cancel(std::exchange(m_sceneRequest, 0));
    m_scenesLoaded = false;
    ++m_discoverSourceRevision;
    m_awaitingScenes = false;
    m_scenes.clear();
    m_scenePage = 1;
    m_sceneFilter.clear();
    m_sceneReplaceQueue = false;
    m_sceneHandoff = false;
    m_discoverHasMore = true;
    m_discoverTailFailed = false;
    cancelCardRequests();
    for (auto *card : m_recommendationCards.all())
        card->clear();
    const auto instance = m_instances.value(m_activePage);
    cancelAll();
    m_instances.clear();
    m_states.fill(Idle);
    m_errors.fill({});
    m_styleSongs.clear();
    m_playlists.clear();
    m_editors.clear();
    m_dailySongs.clear();
    if (m_activePage != "recommend-songs")
        resetDailyHistory();
    m_rankSongs.clear();
    m_freeListen.clear();
    m_discoverFlow.clear();
    m_freeListen.setQuery({});
    m_discoverFlow.setQuery({});
    m_discoverKeys.clear();
    m_styleGroups.clear();
    m_selectedTags.clear();
    m_ranks.clear();
    m_rankTop = {};
    m_rankCatalog = {};
    m_category = "0";
    m_selectedRank = 0;
    m_rankTotal = 0;
    m_activeGroup = 0;
    m_dailyDate.clear();
    m_dailySubtitle.clear();
    // A session change can leave the same route mounted; do not strand it Idle.
    setPage(m_activePage, instance, m_networkEnabled);
}
void DiscoveryService::setPage(const QString &name, const QString &instance, bool networkEnabled)
{
    if (m_closed)
        return;
    if (name != m_activePage) {
        for (int i = 0; i < PartCount; ++i)
            if (Part(i) != DiscoverFlow || !discoverFlowActive())
                cancel(Part(i));
        cancelCardRequests();
        m_cardDemand.clear();
        for (auto *card : m_recommendationCards.all())
            card->collection()->setMetadataActive(false);
    }
    m_activePage = name;
    m_networkEnabled = networkEnabled;
    syncFmPreview();
    for (auto *feed : m_feeds)
        feed->setNetworkEnabled(networkEnabled);
    m_styleSongs.setMetadataActive(networkEnabled &&
                                   (name == "home" || name == "recommendation-detail"));
    m_rankSongs.setMetadataActive(networkEnabled && name == "ranking");
    m_freeListen.setMetadataActive(networkEnabled && name == "free-listen");
    m_discoverFlow.setMetadataActive(networkEnabled && name == "discover-flow");
    const bool firstVisit = !m_instances.contains(name);
    if (firstVisit || m_instances.value(name) != instance) {
        m_instances.insert(name, instance);
        if (name == "home") {
            cancelCardRequests();
            for (auto *card : m_recommendationCards.all())
                card->clear();
            for (auto p : {Style, Daily}) {
                cancel(p);
                m_states[p] = Idle;
            }
            m_styleGroups.clear();
            m_selectedTags.clear();
            m_styleSongs.clear();
            m_dailyDate.clear();
            m_dailySubtitle.clear();
            m_activeGroup = 0;
        }
        if (name == "explore") {
            for (auto part : {Playlists, Editors}) {
                cancel(part);
                m_states[part] = Idle;
                m_errors[part].clear();
            }
            m_playlists.clear();
            m_editors.clear();
            m_category = "0";
        }
        if (name == "recommend-songs") {
            resetDailyHistory();
            // The home card already owns today's source. A new instance after
            // refresh or eviction must still read a fresh recommendation.
            if (!firstVisit || m_states[Daily] != Ready) {
                cancel(Daily);
                m_states[Daily] = Idle;
                m_dailySongs.clear();
                m_dailyDate.clear();
                m_dailySubtitle.clear();
            }
        }
        if (name == "ranking") {
            for (auto p : {RankTop, RankCatalog, RankSongs}) {
                cancel(p);
                m_states[p] = Idle;
            }
            m_ranks.clear();
            m_rankTop = {};
            m_rankCatalog = {};
            m_rankSongs.clear();
            m_rankSongs.setQuery({});
            m_selectedRank = 0;
            m_rankTotal = 0;
        }
        if (name == "free-listen") {
            cancel(FreeListen);
            m_states[FreeListen] = Idle;
            m_freeListen.clear();
            m_freeListen.setQuery({});
        }
        if (name == "discover-flow") {
            cancel(DiscoverFlow);
            m_states[DiscoverFlow] = Idle;
            m_discoverFlow.clear();
            m_discoverFlow.setQuery({});
            m_discoverKeys.clear();
            m_discoverFollowQueue = !m_sceneReplaceQueue;
            m_discoverMirror.clear();
            syncDiscoverQueue();
            auto *preview = m_recommendationCards.find("3107");
            if (!discoverFlowActive() && m_listenMode == "standard" && m_sceneId.isEmpty() &&
                preview && preview->status() == Ready && preview->collection()->totalCount() > 0 &&
                preview->collection()->storageReady()) {
                m_discoverFlow.replaceSourceRange(*preview->collection(), 0,
                                                  preview->collection()->totalCount());
                m_scenePage = 2;
                m_states[DiscoverFlow] = Ready;
            }
        }
    }
    m_dailySongs.setMetadataActive(networkEnabled && name == "recommend-songs" &&
                                   m_historyDate.isEmpty());
    m_dailyHistorySongs.setMetadataActive(networkEnabled && name == "recommend-songs" &&
                                          !m_historyDate.isEmpty());
    if (networkEnabled) {
        if (name == "explore")
            for (auto p : {Playlists, Editors}) {
                if (m_states[p] == Idle)
                    request(p);
            }
        if (name == "recommend-songs") {
            const auto part = m_historyDate.isEmpty() ? Daily : DailyHistorySongs;
            if (m_states[part] == Idle)
                request(part);
        }
        if (name == "ranking") {
            for (auto part : {RankTop, RankCatalog})
                if (m_states[part] == Idle)
                    request(part);
            if (m_selectedRank && m_states[RankSongs] == Idle)
                request(RankSongs);
        }
        if (name == "free-listen" && m_states[FreeListen] == Idle)
            request(FreeListen);
        if (name == "discover-flow") {
            loadScenes();
            if (m_states[DiscoverFlow] == Idle &&
                (m_listenMode == "classic" || m_sceneId.isEmpty() || m_scenesLoaded))
                request(DiscoverFlow);
        }
    }
    if ((name == "recommendation-detail" || name == "new-song") && m_detailCard)
        activateCard(m_detailCard->key(), true);
    if (name == "home")
        for (const auto &key : m_cardDemand) {
            auto *card = m_recommendationCards.find(key);
            if (card && card->status() == Idle)
                requestCard(card->tabCard());
        }
    emit changed();
}
SongCatalogModel *DiscoveryService::partModel(Part part)
{
    switch (part) {
    case Style:
        return &m_styleSongs;
    case Playlists:
        return &m_playlists;
    case Editors:
        return &m_editors;
    case Daily:
        return &m_dailySongs;
    case DailyHistorySongs:
        return &m_dailyHistorySongs;
    case RankSongs:
        return &m_rankSongs;
    case FreeListen:
        return &m_freeListen;
    case DiscoverFlow:
        return &m_discoverFlow;
    default:
        return nullptr;
    }
}
void DiscoveryService::beginSnapshot(Part part)
{
    auto *model = partModel(part);
    auto scope = QString::number(int(part));
    if (part == Style)
        scope += ":" + m_selectedTags.join(",");
    if (part == Playlists)
        scope += ":" + m_category;
    if (part == DailyHistorySongs)
        scope += ":" + m_historyDate;
    if (part == RankSongs)
        scope += ":" + QString::number(m_selectedRank);
    if (part == DiscoverFlow)
        scope += ":" + m_listenMode + (m_listenMode == "standard" ? ":" + m_sceneId : QString{});
    const auto start = m_publications[part].begin(m_api.sessionRevision(), scope,
                                                  model && model->totalCount() > 0);
    m_tokens[part] = start.token;
    if (start.clear && model)
        model->clear();
}
void DiscoveryService::request(Part part, bool append)
{
    if (m_closed || !m_networkEnabled)
        return;
    const bool home =
        (part == Style && (m_activePage == "home" || m_activePage == "recommendation-detail")) ||
        ((part == Playlists || part == Editors) && m_activePage == "explore");
    const bool daily =
        part == Daily && (m_activePage == "recommend-songs" || m_activePage == "home" ||
                          m_activePage == "recommendation-detail");
    const bool more = part == DailyMore && m_activePage == "recommend-songs" &&
                      m_historyDate.isEmpty() && m_states[Daily] == Ready &&
                      (m_states[DailyMore] == Idle || m_states[DailyMore] == Error);
    const bool history =
        m_activePage == "recommend-songs" &&
        (part == DailyHistoryDates || (part == DailyHistorySongs && !m_historyDate.isEmpty()));
    const bool ranking = part >= RankTop && part <= RankSongs && m_activePage == "ranking";
    const bool freeListen = part == FreeListen && m_activePage == "free-listen";
    const bool discoverFlow =
        part == DiscoverFlow && (m_activePage == "discover-flow" || discoverFlowActive());
    if (!home && !daily && !more && !history && !ranking && !freeListen && !discoverFlow)
        return;
    if (part == DiscoverFlow && m_listenMode == "standard" && !m_sceneId.isEmpty() &&
        !m_scenesLoaded) {
        m_awaitingScenes = true;
        m_states[DiscoverFlow] = Loading;
        loadScenes();
        emit changed();
        return;
    }
    if (part == Daily)
        cancel(DailyMore);
    cancel(part);
    if ((part == Daily || part == Style) &&
        (m_activePage == "home" || m_activePage == "recommendation-detail")) {
        int inFlight = m_cardPending.size();
        for (const auto &pending : m_pending)
            if (pending.part == Daily || pending.part == Style)
                ++inFlight;
        if (inFlight >= 3) {
            m_states[part] = Idle;
            emit changed();
            return;
        }
    }
    if (!append)
        beginSnapshot(part);
    m_errors[part].clear();
    m_states[part] = Loading;
    quint64 id = 0;
    switch (part) {
    case Style:
        id = m_api.styleRecommendations(m_selectedTags);
        break;
    case Playlists:
        id = m_api.recommendedPlaylists(m_category);
        break;
    case Editors:
        id = m_api.editorPlaylists();
        break;
    case Daily:
        id = m_api.dailyRecommendations();
        break;
    case DailyMore:
        id = m_api.dailyMore();
        break;
    case DailyHistoryDates:
        id = m_api.dailyHistoryDates();
        break;
    case DailyHistorySongs:
        id = m_api.dailyHistorySongs(m_historyNames.value(m_historyDate),
                                     QString(m_historyDate).remove('-'));
        break;
    case RankTop:
        id = m_api.recommendedRanks();
        break;
    case RankCatalog:
        id = m_api.rankCatalog();
        break;
    case RankSongs:
        id = m_api.rankSongs(m_selectedRank);
        break;
    case FreeListen:
        id = m_api.freeListenSongs();
        break;
    case DiscoverFlow: {
        if (!append) {
            m_scenePage = 1;
            m_sceneFilter.clear();
        }
        if (m_listenMode == "classic")
            id = m_api.discoverRecommendations(4);
        else if (m_sceneId.isEmpty())
            id = m_api.freeListenSongs(m_scenePage);
        else if (m_sceneId == "red_heart_radio" || m_sceneId == "niche_radio") {
            ApiClient::FmRequest query;
            query.mode =
                m_sceneId == "niche_radio" ? ApiClient::FmMode::Small : ApiClient::FmMode::Normal;
            id = m_api.personalFm(query);
        } else {
            for (const auto &scene : m_scenes) {
                const auto entry = scene.toMap();
                if (entry["id"].toString() == m_sceneId)
                    id = m_api.freeListenSceneSongs(entry["tagid"].toUInt(), m_sceneFilter);
            }
        }
        break;
    }
    case PartCount:
        break;
    }
    if (id) {
        Pending pending{part, m_api.sessionRevision(), append};
        if (part == DiscoverFlow && discoverFlowActive()) {
            pending.queue = m_playback.queue();
            pending.queueRevision = pending.queue->revision();
        }
        m_pending.insert(id, pending);
    } else {
        m_states[part] = Error;
        m_errors[part] = tr("请求未能启动");
        if (part == DailyMore)
            emit notice(tr("加载 VIP 推荐失败，请重试"), 2);
    }
    emit changed();
}
void DiscoveryService::loadFreeListen()
{
    request(FreeListen);
}
QJsonArray DiscoveryService::discoverRows(const QJsonObject &payload, bool append)
{
    QJsonArray result;
    for (const auto &value : DiscoverQueueController::songs(payload)) {
        const auto key = value.toObject().value("id").toString();
        // Drop rows without a key and deduplicate repeated keys.
        if (key.isEmpty() || m_discoverKeys.contains(key) ||
            (append && m_discoverFlow.sourceIndexOf(key) >= 0))
            continue;
        m_discoverKeys.insert(key);
        result.append(value);
    }
    return result;
}
void DiscoveryService::loadDiscoverFlow(bool append)
{
    m_discoverTailFailed = false;
    if (!append) {
        m_discoverHasMore = true;
        m_discoverFollowQueue = false;
        m_discoverAppendWait = false;
    }
    if (append && !m_discoverHasMore)
        return;
    if (append && m_discoverFollowQueue && discoverFlowActive()) {
        m_discoverAppendWait = true;
        m_states[DiscoverFlow] = Loading;
        emit changed();
        if (!m_playback.discoverQueue()->replenish()) {
            m_discoverAppendWait = false;
            m_states[DiscoverFlow] = Ready;
            emit notice(tr("暂时没有新的推荐歌曲，请稍后重试"), 0);
            emit changed();
        }
        return;
    }
    request(DiscoverFlow, append);
}
void DiscoveryService::syncDiscoverQueue()
{
    if (m_closed || m_discoverMerging || !m_discoverFollowQueue || !discoverFlowActive())
        return;
    auto *queue = m_playback.queue();
    if (m_discoverMirror != queue || m_discoverMirrorRevision != queue->revision()) {
        m_discoverMirror = queue;
        m_discoverMirrorRevision = queue->revision();
        const auto revision = queue->revision();
        const auto session = m_api.sessionRevision();
        const auto sourceRevision = m_discoverSourceRevision;
        const QPointer<PlaybackQueueModel> source = queue;
        queue->requestTracks(this, [this, source, revision, session,
                                    sourceRevision](PlaybackTracks tracks, QString error) {
            if (m_closed || !source || session != m_api.sessionRevision() ||
                sourceRevision != m_discoverSourceRevision || !m_discoverFollowQueue ||
                !discoverFlowActive() || source != m_playback.queue() ||
                source->revision() != revision)
                return;
            if (!error.isEmpty()) {
                m_discoverMirror.clear();
                m_states[DiscoverFlow] = Error;
                m_errors[DiscoverFlow] = error;
                emit changed();
                return;
            }
            QJsonArray rows;
            for (const auto &track : tracks)
                rows.append(track.toCatalog());
            m_discoverFlow.replaceSongs(rows);
            emit changed();
        });
    }
    if (!m_discoverAppendWait)
        m_states[DiscoverFlow] = Ready;
}
void DiscoveryService::playDiscover(const QString &id)
{
    const auto sourceRevision = m_discoverSourceRevision;
    m_discoverFlow.requestTracks(false, this, [this, id, sourceRevision](PlaybackTracks tracks) {
        if (m_closed || sourceRevision != m_discoverSourceRevision || m_awaitingScenes)
            return;
        for (int index = 0; index < tracks.size(); ++index)
            if (tracks[index].id == id) {
                cancel(DiscoverFlow);
                m_discoverAppendWait = false;
                // A swipe always adopts the page's complete context, independently
                // of the ordinary single-song queue preference.
                m_discoverFollowQueue = true;
                m_playback.playTracks(tracks, index, tr("概念免费听"),
                                      DiscoverQueueController::queueKey());
                syncDiscoverQueue();
                return;
            }
    });
}
void DiscoveryService::notify(const QString &message, int tone)
{
    if (!message.isEmpty())
        emit notice(message, tone);
}
void DiscoveryService::succeeded(quint64 id, const QByteArray &bytes)
{
    if (id == m_sceneRequest && id) {
        m_sceneRequest = 0;
        if (m_closed || m_sceneSession != m_api.sessionRevision())
            return;
        m_scenes = QJsonDocument::fromJson(bytes).array().toVariantList();
        m_scenesLoaded = true;
        bool found = m_sceneId.isEmpty();
        for (const auto &scene : m_scenes)
            found |= scene.toMap()["id"].toString() == m_sceneId;
        if (!found) {
            m_sceneId.clear();
            if (m_preferences)
                m_preferences->setValue(SettingsKeys::Discovery::FreeListenScene, m_sceneId);
        }
        const bool resume = m_awaitingScenes;
        m_awaitingScenes = false;
        if (m_listenMode == "standard" &&
            (m_activePage == "discover-flow" || discoverFlowActive()) &&
            (m_states[DiscoverFlow] == Idle || resume))
            request(DiscoverFlow);
        emit changed();
        return;
    }
    if (acceptCard(id, bytes))
        return;
    if (!m_pending.contains(id))
        return;
    const auto pending = m_pending.take(id);
    if (pending.session != m_api.sessionRevision() || m_closed)
        return;
    const auto document = QJsonDocument::fromJson(bytes);
    const auto o = document.object();
    const auto part = pending.part;
    m_states[part] = Ready;
    const QPointer<DiscoveryService> guard(this);
    const auto session = m_api.sessionRevision();
    auto commit = [&] {
        switch (part) {
        case Style: {
            const bool initial = m_styleGroups.isEmpty();
            const auto groups = o["groups"].toArray();
            if (!groups.isEmpty())
                m_styleGroups = groups.toVariantList();
            if (m_activeGroup >= m_styleGroups.size())
                m_activeGroup = 0;
            if (initial && m_selectedTags.isEmpty())
                for (const auto &group : m_styleGroups)
                    for (const auto &tag : group.toMap()["child"].toList()) {
                        const auto entry = tag.toMap();
                        if (entry["default"].toInt() == 1)
                            m_selectedTags.append(entry["id"].toString());
                    }
            m_styleSongs.replaceSongs(o["songs"].toArray(), true);
            break;
        }
        case Playlists:
            m_playlists.replaceCards(document.array());
            break;
        case Editors:
            m_editors.replaceCards(document.array());
            break;
        case Daily:
            m_states[DailyMore] = Idle;
            m_errors[DailyMore].clear();
            m_dailySongs.replaceSongs(o["songs"].toArray(), true);
            if (!guard || session != m_api.sessionRevision())
                return;
            m_dailyDate = QDate::fromString(o["date"].toString(), "yyyyMMdd").toString(Qt::ISODate);
            m_dailySubtitle = o["subtitle"].toString();
            // The directory can arrive before today's date. Retire a selection
            // that turns out to be today, including its outstanding track request.
            if (m_historyNames.remove(m_dailyDate)) {
                m_historyDates.removeAll(m_dailyDate);
                if (m_historyDate == m_dailyDate)
                    changeHistoryDate({});
                else
                    emit dailyHistoryChanged();
            }
            break;
        case DailyMore: {
            // This batch belongs to today's existing catalog. Its count and
            // load errors never replace the base daily snapshot or its date.
            const auto rows = o["songs"].toArray();
            QSet<QString> seen;
            QJsonArray additions;
            for (const auto &row : rows) {
                const auto key = row.toObject().value("id").toVariant().toString().trimmed();
                if (!key.isEmpty()) {
                    if (seen.contains(key) || m_dailySongs.sourceIndexOf(key) >= 0)
                        continue;
                    seen.insert(key);
                }
                additions.append(row);
            }
            if (rows.isEmpty())
                emit notice(tr("今天暂无更多 VIP 推荐"), 0);
            else if (additions.isEmpty())
                emit notice(tr("推荐歌曲已在列表中"), 0);
            else {
                m_dailySongs.appendSongs(additions);
                emit notice(tr("已追加 %1 首 VIP 推荐").arg(additions.size()), 1);
            }
            break;
        }
        case DailyHistoryDates:
            m_historyDates.clear();
            m_historyNames.clear();
            for (const auto &value : o["days"].toArray()) {
                const auto day = value.toObject();
                const auto date =
                    QDate::fromString(day["date"].toString(), "yyyyMMdd").toString(Qt::ISODate);
                const auto name = day["history_name"].toString();
                if (date.isEmpty() || name.trimmed().isEmpty() || date == m_dailyDate ||
                    m_historyNames.contains(date))
                    continue;
                m_historyDates.append(date);
                m_historyNames.insert(date, name);
            }
            emit dailyHistoryChanged();
            break;
        case DailyHistorySongs:
            m_dailyHistorySongs.replaceSongs(o["songs"].toArray(), true);
            break;
        case RankTop:
            m_rankTop = document.array();
            mergeRanks();
            break;
        case RankCatalog:
            m_rankCatalog = document.array();
            mergeRanks();
            break;
        case RankSongs:
            m_rankSongs.replaceSongs(o["songs"].toArray(), true);
            if (!guard || session != m_api.sessionRevision())
                return;
            m_rankTotal = quint64(o["total"].toInteger());
            break;
        case FreeListen:
            // Replace the whole list, including when the response is empty.
            m_freeListen.replaceSongs(o["songs"].toArray(), true);
            break;
        case DiscoverFlow: {
            ++m_scenePage;
            for (const auto &song : o["songs"].toArray()) {
                const auto object = song.toObject();
                const auto hash = object["hash"].toString();
                if (!hash.isEmpty())
                    m_sceneFilter.append(hash);
            }
            while (m_sceneFilter.size() > 200)
                m_sceneFilter.removeFirst();
            if (pending.append && m_discoverFlow.totalCount() > 0) {
                const auto rows = discoverRows(o, true);
                m_discoverHasMore = !rows.isEmpty() && o["is_end"].toInt() != 1;
                if (rows.isEmpty())
                    // Show an informational notice when an append batch returns no new rows.
                    emit notice(tr("暂时没有新的推荐歌曲，请稍后重试"), 0);
                else
                    m_discoverFlow.appendSongs(rows);
            } else {
                m_discoverKeys.clear();
                const auto rows = discoverRows(o);
                m_discoverHasMore = !rows.isEmpty() && o["is_end"].toInt() != 1;
                m_discoverFlow.replaceSongs(rows, true);
                if (!guard || session != m_api.sessionRevision())
                    return;
                // A successful fetch without items shows the no-recommendations error card.
                if (rows.isEmpty()) {
                    m_states[part] = Error;
                    m_errors[part] = tr("暂时没有推荐歌曲");
                }
            }
            if (!discoverFlowActive())
                m_sceneReplaceQueue = false;
            if (pending.queue && discoverFlowActive() && pending.queue == m_playback.queue() &&
                pending.queueRevision == pending.queue->revision() &&
                (pending.append || m_sceneReplaceQueue)) {
                PlaybackTracks incoming;
                for (const auto &value : DiscoverQueueController::songs(o)) {
                    auto track = PlaybackTrack::fromDomain(value.toObject());
                    if (track.playable())
                        incoming.append(std::move(track));
                }
                m_discoverMerging = true;
                const auto before = pending.queue->rowCount();
                const bool replacing = m_sceneReplaceQueue;
                if (m_sceneReplaceQueue && !incoming.isEmpty()) {
                    const auto current = m_playback.currentTrack();
                    incoming.removeIf([&](const auto &track) { return track.id == current.id; });
                    incoming.prepend(current);
                    pending.queue->replace(incoming, 0);
                    m_sceneReplaceQueue = false;
                    m_sceneHandoff = true;
                } else
                    m_playback.queueCatalog()->appendTo(DiscoverQueueController::queueKey(),
                                                        incoming);
                m_discoverMerging = false;
                m_playback.discoverQueue()->completeFeed(
                    this, pending.queue->rowCount() > before || (replacing && incoming.size() > 1));
            }
            break;
        }
        case PartCount:
            break;
        }
    };
    if (pending.append)
        commit();
    else
        m_publications[part].publishValue(m_tokens[part], true, {}, commit);
    if (!guard || session != m_api.sessionRevision())
        return;
    emit changed();
    for (const auto &key : m_cardDemand) {
        auto *card = m_recommendationCards.find(key);
        if (card && card->status() == Idle)
            requestCard(card->tabCard());
    }
}
void DiscoveryService::failed(quint64 id, const QString &error)
{
    if (id == m_sceneRequest && id) {
        m_sceneRequest = 0;
        m_scenesLoaded = true;
        m_scenes.clear();
        m_sceneId.clear();
        const bool resume = m_awaitingScenes;
        m_awaitingScenes = false;
        if (m_listenMode == "standard" &&
            (m_activePage == "discover-flow" || discoverFlowActive()) &&
            (m_states[DiscoverFlow] == Idle || resume))
            request(DiscoverFlow);
        emit changed();
        return;
    }

    if (failCard(id, error))
        return;
    if (!m_pending.contains(id))
        return;
    const auto pending = m_pending.take(id);
    if (pending.session != m_api.sessionRevision() || m_closed)
        return;
    if (pending.part == DiscoverFlow && pending.append && m_discoverFlow.count() > 0) {
        m_discoverTailFailed = true;
        m_playback.discoverQueue()->completeFeed(this, false, error);
        // A failed append keeps existing rows usable and clears loadingMore
        // without replacing the page with an error state.
        m_states[pending.part] = Ready;
        m_errors[pending.part].clear();
        emit changed();
        return;
    }
    m_states[pending.part] = Error;
    m_errors[pending.part] = error;
    if (pending.part == DailyHistoryDates || pending.part == DailyMore)
        emit notice(error, 2);
    if (pending.part == RankTop || pending.part == RankCatalog)
        mergeRanks();
    if (pending.part == DiscoverFlow && !pending.append && m_activePage == "discover-flow")
        emit notice(tr("推荐歌曲加载失败，请稍后重试"), 2);
    m_publications[pending.part].cancel();
    emit changed();
    for (const auto &key : m_cardDemand) {
        auto *card = m_recommendationCards.find(key);
        if (card && card->status() == Idle)
            requestCard(card->tabCard());
    }
}
void DiscoveryService::syncFmPreview()
{
    m_playback.personalFm()->setPageActive(
        !m_closed &&
            (m_activePage == "personal-fm" || (m_activePage == "home" && !m_fmPreviews.isEmpty())),
        m_networkEnabled && !m_closed);
}
void DiscoveryService::setFmPreviewActive(QObject *consumer, bool active)
{
    if (!consumer || m_closed)
        return;
    if (active && !m_fmPreviews.contains(consumer))
        m_fmPreviews.insert(consumer,
                            connect(consumer, &QObject::destroyed, this, [this, consumer] {
                                m_fmPreviews.remove(consumer);
                                syncFmPreview();
                            }));
    else if (!active && m_fmPreviews.contains(consumer))
        disconnect(m_fmPreviews.take(consumer));
    syncFmPreview();
}
QVariantList DiscoveryService::recommendedRanks() const
{
    QVariantList result;
    QSet<quint64> seen;
    for (const auto &entry : m_rankTop) {
        const auto id = quint64(entry.toObject()["id"].toInteger());
        if (seen.contains(id))
            continue;
        for (const auto &rank : m_ranks)
            if (rank.toMap()["id"].toULongLong() == id) {
                result.append(rank);
                seen.insert(id);
                break;
            }
    }
    return result;
}
void DiscoveryService::mergeRanks()
{
    // Recommendation membership and order belong to rank_top, not catalog ranktype
    // or a fixed list of names. Keep the complete directory behind those entries.
    for (auto part : {RankTop, RankCatalog})
        if (m_states[part] == Idle || m_states[part] == Loading)
            return;
    m_ranks.clear();
    QSet<quint64> seen;
    for (const auto &entry : m_rankTop) {
        auto rank = entry.toObject();
        const auto id = quint64(rank["id"].toInteger());
        if (rank["id"].isDouble() && seen.contains(id))
            continue;
        for (const auto &entry : m_rankCatalog) {
            const auto detail = entry.toObject();
            if (!rank["id"].isDouble() || detail["id"] != rank["id"])
                continue;
            for (auto it = detail.begin(); it != detail.end(); ++it)
                if (rank[it.key()].isUndefined() || rank[it.key()].isNull() ||
                    (rank[it.key()].isString() && rank[it.key()].toString().isEmpty()) ||
                    (it.key() == "published_at" && !it.value().isNull()))
                    rank[it.key()] = it.value();
            break;
        }
        m_ranks.append(rank.toVariantMap());
        if (rank["id"].isDouble())
            seen.insert(id);
    }
    for (const auto &entry : m_rankCatalog) {
        const auto rank = entry.toObject();
        const auto id = quint64(rank["id"].toInteger());
        if (rank["id"].isDouble() && seen.contains(id))
            continue;
        m_ranks.append(rank.toVariantMap());
        if (rank["id"].isDouble())
            seen.insert(id);
    }
    if (!m_selectedRank && !m_ranks.isEmpty()) {
        m_selectedRank = m_ranks.first().toMap()["id"].toULongLong();
        request(RankSongs);
    }
}
void DiscoveryService::retry(Part part)
{
    if (part < 0 || part >= PartCount)
        return;
    request(part);
}
void DiscoveryService::resetDailyHistory()
{
    for (auto part : {DailyHistoryDates, DailyHistorySongs}) {
        cancel(part);
        m_states[part] = Idle;
        m_errors[part].clear();
    }
    m_historyDate.clear();
    m_historyNames.clear();
    m_historyDates.clear();
    m_dailyHistorySongs.finishCacheRecovery();
    m_dailyHistorySongs.clear();
    emit dailyHistoryChanged();
}
void DiscoveryService::loadDailyHistory()
{
    if (m_states[DailyHistoryDates] == Idle || m_states[DailyHistoryDates] == Error)
        request(DailyHistoryDates);
}
void DiscoveryService::loadDailyMore()
{
    request(DailyMore);
}
void DiscoveryService::selectDailyDate(const QString &date)
{
    if (m_closed || m_activePage != "recommend-songs" || date == m_historyDate ||
        (!date.isEmpty() && !m_historyNames.contains(date)))
        return;
    changeHistoryDate(date);
    const auto part = date.isEmpty() ? Daily : DailyHistorySongs;
    if (m_states[part] == Idle)
        request(part);
    emit changed();
}
void DiscoveryService::changeHistoryDate(const QString &date)
{
    cancel(DailyMore);
    cancel(DailyHistorySongs);
    m_states[DailyHistorySongs] = Idle;
    m_errors[DailyHistorySongs].clear();
    m_dailyHistorySongs.finishCacheRecovery();
    m_dailyHistorySongs.clear();
    m_historyDate = date;
    const bool active = m_networkEnabled && m_activePage == "recommend-songs";
    m_dailySongs.setMetadataActive(active && date.isEmpty());
    m_dailyHistorySongs.setMetadataActive(active && !date.isEmpty());
    if (!date.isEmpty())
        m_historyActions.setQueueContext(queueTitle(&m_dailyHistorySongs),
                                         queueKey(&m_dailyHistorySongs));
    emit dailyHistoryChanged();
}
void DiscoveryService::selectCategory(const QString &value)
{
    if (m_activePage != "explore" || m_category == value || (value != "0" && value != "11292"))
        return;
    m_category = value;
    request(Playlists);
    emit changed();
}
void DiscoveryService::selectStyleGroup(int value)
{
    if (value < 0 || value >= m_styleGroups.size() || value == m_activeGroup)
        return;
    m_activeGroup = value;
    emit changed();
}
void DiscoveryService::toggleTag(const QString &value)
{
    bool known = false;
    for (const auto &group : m_styleGroups)
        for (const auto &tag : group.toMap()["child"].toList())
            known |= tag.toMap()["id"] == value;
    if (!known || m_activePage != "home")
        return;
    if (m_selectedTags.contains(value))
        m_selectedTags.removeAll(value);
    else
        m_selectedTags.append(value);
    request(Style);
    emit changed();
}
void DiscoveryService::selectRank(quint64 id)
{
    if (m_activePage != "ranking" || id == m_selectedRank)
        return;
    if (std::none_of(m_ranks.cbegin(), m_ranks.cend(),
                     [&](const auto &v) { return v.toMap()["id"].toULongLong() == id; }))
        return;
    m_selectedRank = id;
    m_rankTotal = 0;
    m_rankSongs.clear();
    request(RankSongs);
    emit changed();
}
QString DiscoveryService::queueKey(const SongCatalogModel *m) const
{
    if (m == &m_styleSongs)
        return "queue:home:style-recommend:" +
               (m_selectedTags.isEmpty() ? "default" : m_selectedTags.join("-"));
    if (m == &m_dailySongs)
        return "queue:daily-recommend";
    if (m == &m_dailyHistorySongs)
        return "queue:daily-recommend:" + m_historyDate;
    if (m == &m_freeListen)
        return "queue:free-listen";
    if (m == &m_discoverFlow)
        return "queue:home-discover";
    return "queue:ranking:" + QString::number(m_selectedRank);
}
QString DiscoveryService::queueTitle(const SongCatalogModel *m) const
{
    return m == &m_styleSongs          ? tr("风格推荐")
           : m == &m_dailySongs        ? tr("每日推荐")
           : m == &m_dailyHistorySongs ? tr("每日推荐 · %1").arg(m_historyDate)
           : m == &m_freeListen        ? tr("概念免费听")
           : m == &m_discoverFlow      ? tr("概念免费听")
                                       : selectedRank()["title"].toString();
}
void DiscoveryService::play(SongCatalogModel *model, const QString &id, bool replaceContext,
                            bool selectedOnly)
{
    if (auto *a = actions(model))
        a->play(id, replaceContext, selectedOnly);
}
void DiscoveryService::appendSelected(SongCatalogModel *model)
{
    if (auto *a = actions(model))
        a->appendSelected();
}
void DiscoveryService::addSelection(SongCatalogModel *model)
{
    if (auto *a = actions(model))
        a->addSelection();
}
void DiscoveryService::addSong(SongCatalogModel *model, const QString &id)
{
    if (auto *a = actions(model))
        a->addSong(id);
}
void DiscoveryService::appendSong(SongCatalogModel *model, const QString &id, bool next)
{
    if (auto *a = actions(model))
        a->appendSong(id, next);
}
void DiscoveryService::copySong(SongCatalogModel *model, const QString &id)
{
    if (auto *a = actions(model))
        a->copySong(id);
}
} // namespace EchoMusic
