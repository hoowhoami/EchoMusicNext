#include "DiscoveryService.h"
#include "SettingsKeys.h"
#include <utility>
namespace EchoMusic
{
void DiscoveryService::setPreferences(SettingsStore *preferences)
{
    m_preferences = preferences;
    m_recommendationCards.setPreferences(preferences);
    m_sceneId = preferences
                    ? preferences->value(SettingsKeys::Discovery::FreeListenScene).toString()
                    : QString{};
    m_listenMode =
        preferences &&
                preferences->value(SettingsKeys::Discovery::FreeListenMode).toString() == "classic"
            ? "classic"
            : "standard";
    bindDiscoverQueue();
    emit changed();
}
QVariantList DiscoveryService::scenes() const
{
    QVariantList result{QVariantMap{{"id", QString{}}, {"name", tr("默认")}}};
    result.append(m_scenes);
    return result;
}
QString DiscoveryService::sceneLabel() const
{
    for (const auto &scene : m_scenes)
        if (scene.toMap()["id"].toString() == m_sceneId)
            return scene.toMap()["name"].toString();
    return tr("默认");
}
void DiscoveryService::loadScenes()
{
    if (m_closed || !m_networkEnabled || m_listenMode != "standard" || m_sceneRequest ||
        m_scenesLoaded)
        return;
    m_sceneSession = m_api.sessionRevision();
    m_sceneRequest = m_api.freeListenScenes();
}
void DiscoveryService::selectScene(const QString &id)
{
    if (m_closed || m_listenMode != "standard")
        return;
    if (id == m_sceneId) {
        if (m_preferences)
            m_preferences->setValue(SettingsKeys::Discovery::FreeListenScene, id);
        return;
    }
    bool found = id.isEmpty();
    for (const auto &scene : m_scenes)
        found |= scene.toMap()["id"].toString() == id;
    if (!found)
        return;
    m_sceneId = id;
    if (m_preferences)
        m_preferences->setValue(SettingsKeys::Discovery::FreeListenScene, id);
    restartDiscoverSource();
}
void DiscoveryService::selectListenMode(const QString &mode)
{
    if (m_closed || (mode != "standard" && mode != "classic") || mode == m_listenMode)
        return;
    m_listenMode = mode;
    if (m_preferences)
        m_preferences->setValue(SettingsKeys::Discovery::FreeListenMode, mode);
    if (mode == "classic" && m_sceneRequest)
        m_api.cancel(std::exchange(m_sceneRequest, 0));
    restartDiscoverSource();
}
void DiscoveryService::restartDiscoverSource()
{
    cancel(DiscoverFlow);
    ++m_discoverSourceRevision;
    m_awaitingScenes = false;
    m_discoverFollowQueue = false;
    m_discoverHasMore = true;
    m_discoverTailFailed = false;
    m_discoverAppendWait = false;
    m_sceneHandoff = false;
    m_sceneReplaceQueue = discoverFlowActive();
    m_states[DiscoverFlow] = Idle;
    m_discoverKeys.clear();
    m_discoverFlow.clear();
    emit changed();
    request(DiscoverFlow);
}
void DiscoveryService::bindDiscoverQueue()
{
    if (m_closed || !discoverFlowActive())
        return;
    m_playback.discoverQueue()->bindFeed(DiscoverQueueController::queueKey(), this,
                                         [this] { return requestDiscoverTail(); });
}
bool DiscoveryService::requestDiscoverTail()
{
    if (m_closed || !m_networkEnabled || !discoverFlowActive() || !m_discoverHasMore ||
        m_states[DiscoverFlow] == Error || m_discoverTailFailed)
        return false;
    if (m_awaitingScenes)
        return m_sceneRequest != 0;
    for (const auto &pending : m_pending)
        if (pending.part == DiscoverFlow)
            return true;
    request(DiscoverFlow, true);
    return m_states[DiscoverFlow] == Loading;
}
void DiscoveryService::playConceptPreview(int index)
{
    auto *card = m_recommendationCards.find("3107");
    if (m_closed || !card || index < 0 || index >= card->collection()->totalCount())
        return;
    cancel(DiscoverFlow);
    const auto sourceRevision = ++m_discoverSourceRevision;
    m_listenMode = "standard";
    m_sceneId.clear();
    if (m_preferences) {
        m_preferences->setValue(SettingsKeys::Discovery::FreeListenScene, m_sceneId);
        m_preferences->setValue(SettingsKeys::Discovery::FreeListenMode, m_listenMode);
    }
    m_awaitingScenes = false;
    m_sceneHandoff = false;
    m_sceneReplaceQueue = false;
    m_discoverHasMore = true;
    m_discoverTailFailed = false;
    m_scenePage = 2;
    m_discoverKeys.clear();
    m_discoverFollowQueue = false;
    m_discoverFlow.replaceSourceRange(*card->collection(), 0, card->collection()->totalCount());
    m_states[DiscoverFlow] = Ready;
    // Resolve the source row asynchronously; presentation caches may be cold.
    const auto revision = m_discoverFlow.commandRevision();
    m_discoverFlow.requestTracks(
        false, this, [this, index, revision, sourceRevision](PlaybackTracks tracks) {
            if (m_closed || sourceRevision != m_discoverSourceRevision ||
                revision != m_discoverFlow.commandRevision() || index >= tracks.size())
                return;
            for (const auto &track : tracks)
                m_discoverKeys.insert(track.id);
            m_discoverFollowQueue = true;
            m_playback.playTracks(tracks, index, tr("概念免费听"),
                                  DiscoverQueueController::queueKey());
            bindDiscoverQueue();
            syncDiscoverQueue();
            emit changed();
        });
    emit changed();
}
} // namespace EchoMusic
