#include "PlaybackSourceRequest.h"
#include "MvAudioSourcePlan.h"
#include "NativeBridge.h"
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLoggingCategory>
#include <QUrl>
#include <QRegularExpression>
#include <algorithm>
#include <QSet>
#include <QFileInfo>
#include <limits>
#include <utility>

namespace EchoMusic
{
Q_LOGGING_CATEGORY(playbackSourceLog, "echo.playback.source")

PlaybackSourceRequest::PlaybackSourceRequest(ApiClient &api, MembershipService &membership,
                                             QObject *parent, CloudAudioIndex *cloud,
                                             PlaybackSourceExtensions *extensions,
                                             NativeBridge *native, DomainAffinity *affinity)
    : QObject(parent), m_affinity(affinity), m_extensions(extensions), m_cloud(cloud),
      m_native(native), m_api(api), m_membership(membership)
{
    m_mvProbeBudget.setSingleShot(true);
    connect(&m_mvProbeBudget, &QTimer::timeout, this, &PlaybackSourceRequest::publishMv);
    if (m_native)
        connect(m_native, &NativeBridge::completed, this,
                [this](quint64 id, quint64 generation, bool success, const QByteArray &bytes) {
                    if (!m_mvProbe || id != m_mvProbe || generation != m_generation ||
                        m_revision != m_api.sessionRevision() || !m_active)
                        return;
                    m_mvProbe = 0;
                    if (success && m_mvProbeIndex < m_mvCandidates.size()) {
                        const auto tracks =
                            QJsonDocument::fromJson(bytes).object().value("tracks").toArray();
                        QJsonObject selected;
                        for (const auto &value : tracks) {
                            const auto track = value.toObject();
                            if (selected.isEmpty() || track.value("selected").toBool())
                                selected = track;
                            if (track.value("selected").toBool())
                                break;
                        }
                        auto candidate = m_mvCandidates[m_mvProbeIndex].toObject();
                        candidate.insert("audio", selected);
                        m_mvCandidates[m_mvProbeIndex] = candidate;
                    }
                    ++m_mvProbeIndex;
                    probeNextMv();
                });
    if (m_cloud)
        connect(m_cloud, &CloudAudioIndex::settled, this, [this] {
            if (m_waitingCloud)
                startCloud();
        });
    connect(&membership, &MembershipService::settled, this, [this] {
        if (m_active && m_membershipTimer.isValid()) {
            logTiming("membership_ready", 0, m_membershipTimer.elapsed());
            m_membershipTimer.invalidate();
        }
        tryStart();
    });
    connect(&api, &ApiClient::succeeded, this, &PlaybackSourceRequest::succeed);
    connect(&api, &ApiClient::failed, this,
            [this](quint64 id, int, const QByteArray &bytes) { fail(id, bytes); });
    connect(&api, &ApiClient::sessionChanged, this, &PlaybackSourceRequest::cancel);
}
void PlaybackSourceRequest::cancel()
{
    if (m_active)
        logTiming("resolve_cancelled");
    m_resolutionTimer.invalidate();
    m_membershipTimer.invalidate();
    m_privilegeTimer.invalidate();
    m_candidateTimer.invalidate();
    ++m_generation;
    delete m_ranking.data();
    m_network.reset();
    m_catalogUrls.clear();
    m_candidatesForScoring = {};
    cancelMvProbe();
    m_mvCandidates = {};
    m_mvUrlIndex = m_mvProbeIndex = 0;
    delete m_extensionJob.data();
    m_extensionJob = nullptr;
    m_beforeTried = m_afterTried = m_finalTried = false;
    m_pluginStage.clear();
    m_context = false;
    m_waitingCloud = false;
    m_cloudTried = m_catalogStarted = m_exhausted = m_mvTried = false;
    m_mvHashes.clear();
    m_mvError.clear();
    m_mvUrls = {};
    m_videoResults.clear();
    const auto videoRequests = std::exchange(m_videoRequests, {});
    for (auto id : videoRequests.keys())
        m_api.cancel(id);
    m_cloudPending = {};
    m_catalogLoudness = {};
    m_recoveredCatalogSource = {};
    m_kind.clear();
    m_roomResolved = false;
    m_active = m_waitingPrivileges = m_hasPlan = false;
    m_catalogRefreshTried = false;
    m_candidates.clear();
    m_candidateIndex = -1;
    for (auto *id : {&m_privilegeRequest, &m_sourceRequest, &m_roomRequest, &m_cloudRequest,
                     &m_mvRequest, &m_loudnessRequest, &m_catalogRefreshRequest}) {
        const auto pending = *id;
        *id = 0;
        if (pending)
            m_api.cancel(pending);
    }
}
void PlaybackSourceRequest::resolve(const PlaybackTrack &track, ApiClient::PlaybackQuality quality,
                                    ApiClient::SoundEffect effect, const QJsonObject &known,
                                    bool compatibility, bool viperEnabled, const QString &roomId,
                                    const QString &preference, bool normalization, bool forceReload,
                                    bool preloading)
{
    cancel();
    m_revision = m_api.sessionRevision();
    m_track = track;
    m_context = true;
    m_preference = preference;
    m_normalize = normalization;
    m_forceReload = forceReload;
    m_preloading = preloading;
    m_resolutionTimer.start();
    logTiming("resolve_started");
    const auto cloud = track.catalogMetadata.value("cloud_source").toObject();
    m_catalogHash = track.catalogMetadata.value("source_kind").toString() == "cloud"
                        ? cloud.value("hash_std").toString()
                        : track.hash;
    m_quality = quality;
    m_effect = effect;
    m_privileges = known;
    m_compatibility = compatibility;
    m_viperEnabled = viperEnabled;
    m_lastError.clear();
    if (!track.localPath.isEmpty()) {
        emit resolved(track, {},
                      {{"urls", QJsonArray{track.localPath}},
                       {"backup_urls", QJsonArray{}},
                       {"duration_ms", double(track.durationMs)}},
                      false, {});
    } else {
        m_active = true;
        if (!roomId.isEmpty()) {
            ListenMusicRequest request;
            request.action = ListenMusicAction::PlaybackUrl;
            request.roomId = roomId;
            request.audio = ListenRoomAudio{track.hash, QString::number(track.songId)};
            m_roomRequest = m_api.listenTogetherMusic(request);
            if (m_roomRequest)
                return;
        }
        if (m_cloud && cloud.isEmpty())
            m_cloud->ensure();
        if (preference == "cloud" || (preference != "catalog" && !cloud.isEmpty()))
            startCloud();
        else
            startCatalog();
    }
}
bool PlaybackSourceRequest::fallbackFromRoom()
{
    if (!m_roomResolved || m_active || m_revision != m_api.sessionRevision())
        return false;
    m_roomResolved = false;
    m_hasPlan = false;
    m_active = true;
    startCatalog();
    return true;
}
void PlaybackSourceRequest::startCatalog()
{
    if (m_revision != m_api.sessionRevision()) {
        cancel();
        return;
    }
    if (m_extensions && !m_beforeTried) {
        m_beforeTried = true;
        runExtension("before-catalog", [this] { startCatalog(); });
        return;
    }
    m_catalogStarted = true;
    if (m_affinity && !m_catalogHash.isEmpty())
        m_network = m_affinity->prefetch();
    if (m_cloud && m_track.catalogMetadata.value("cloud_source").toObject().isEmpty())
        m_cloud->ensure();
    if (m_catalogHash.isEmpty()) {
        afterCatalog();
        return;
    }
    m_waitingPrivileges = m_privileges.isEmpty();
    const auto generation = m_generation;
    m_membershipTimer.start();
    logTiming("membership_started");
    m_membership.ensure();
    if (generation != m_generation)
        return;
    if (m_waitingPrivileges) {
        m_privilegeTimer.start();
        m_privilegeRequest = m_api.songPrivileges({{m_catalogHash, m_track.albumId}});
        logTiming("privileges_started", m_privilegeRequest);
        if (!m_privilegeRequest)
            m_waitingPrivileges = false;
    }
    tryStart();
}
void PlaybackSourceRequest::tryStart()
{
    if (!m_active || m_hasPlan || m_waitingPrivileges || m_catalogRefreshRequest ||
        m_membership.loading() || m_revision != m_api.sessionRevision())
        return;
    if (refreshMissingCatalogResource())
        return;
    logTiming("rights_ready");
    m_hasPlan = true;
    preparePlan();
    requestSource();
}
bool PlaybackSourceRequest::refreshMissingCatalogResource()
{
    // A removed file can still be mapped by the authorized tracker using the
    // retained album audio ID. A replacement hash needs fresh rights; an
    // unchanged hash with authorized URLs is a standard-quality fallback.
    // Other rights failures must not turn into this extra request.
    if (m_catalogRefreshTried || m_privileges.value("resource_error").toInt() != 6 ||
        !m_privileges.value("variants").isArray() ||
        !m_privileges.value("variants").toArray().isEmpty())
        return false;
    m_catalogRefreshTried = true;
    m_catalogRefreshRequest = m_api.playbackSource(m_catalogHash, m_track.albumId, m_track.songId,
                                                   ApiClient::PlaybackQuality::Automatic, {}, {},
                                                   ApiClient::SoundEffect::None, {}, omitOgg());
    logCatalogRefresh("locator-start", m_catalogRefreshRequest, {{"resource_error", 6}});
    if (!m_catalogRefreshRequest) {
        logCatalogRefresh("locator-not-started", 0, {}, true);
        failCatalogRefresh(tr("无法发起播放地址请求"));
    }
    return true;
}
void PlaybackSourceRequest::failCatalogRefresh(const QString &message)
{
    m_waitingPrivileges = false;
    m_hasPlan = true;
    m_lastError = message;
    afterCatalog();
}
void PlaybackSourceRequest::logCatalogRefresh(const char *stage, quint64 request,
                                              const QJsonObject &facts, bool warning) const
{
    if (!(warning ? playbackSourceLog().isWarningEnabled() : playbackSourceLog().isDebugEnabled()))
        return;
    // Fixed stages and numeric/boolean facts only. Never include track identity,
    // signed URLs, provider messages or raw response bodies in this side channel.
    auto entry = facts;
    entry.insert("stage", QString::fromLatin1(stage));
    entry.insert("request", qint64(request));
    entry.insert("generation", qint64(m_generation));
    entry.insert("preloading", m_preloading);
    const auto message = QJsonDocument(entry).toJson(QJsonDocument::Compact);
    if (warning)
        qCWarning(playbackSourceLog).noquote() << message;
    else
        qCDebug(playbackSourceLog).noquote() << message;
}
void PlaybackSourceRequest::preparePlan()
{
    m_candidates =
        PlaybackSourcePlan::catalog(m_catalogHash, m_privileges, m_quality, m_effect,
                                    m_compatibility, m_viperEnabled, m_membership.facts());
    m_lastError = PlaybackSourcePlan::qualityAccessReason(m_quality, m_membership.facts(),
                                                          m_viperEnabled, m_privileges);
    m_candidateIndex = -1;
}
bool PlaybackSourceRequest::omitOgg() const
{
    const auto formats = m_outputFormats ? m_outputFormats() : QStringList{};
    return !formats.isEmpty() && !formats.contains("ogg");
}
void PlaybackSourceRequest::requestSource()
{
    while (++m_candidateIndex < m_candidates.size()) {
        const auto &candidate = m_candidates[m_candidateIndex];
        if (candidate.effect == ApiClient::SoundEffect::None &&
            !m_recoveredCatalogSource.isEmpty()) {
            publish(std::exchange(m_recoveredCatalogSource, {}), "catalog", "standard");
            return;
        }
        m_candidateTimer.start();
        m_sourceRequest =
            m_api.playbackSource(candidate.hash, m_track.albumId, m_track.songId, candidate.quality,
                                 {}, {}, candidate.effect, candidate.originPage, omitOgg());
        logTiming("candidate_started", m_sourceRequest);
        if (m_sourceRequest)
            return;
        m_lastError = tr("无法发起播放地址请求");
    }
    if (!m_recoveredCatalogSource.isEmpty()) {
        publish(std::exchange(m_recoveredCatalogSource, {}), "catalog", "standard");
        return;
    }
    afterCatalog();
}
void PlaybackSourceRequest::succeed(quint64 id, const QByteArray &bytes)
{
    if (m_revision != m_api.sessionRevision())
        return;
    if (id && id == m_privilegeRequest && m_privilegeTimer.isValid()) {
        logTiming("privileges_ready", id, m_privilegeTimer.elapsed());
        m_privilegeTimer.invalidate();
    }
    if (id && id == m_sourceRequest && m_candidateTimer.isValid()) {
        logTiming("candidate_ready", id, m_candidateTimer.elapsed());
        m_candidateTimer.invalidate();
    }
    if (id && id == m_catalogRefreshRequest) {
        m_catalogRefreshRequest = 0;
        const auto source = QJsonDocument::fromJson(bytes).object();
        const auto hash = source.value("hash").toString();
        static const QRegularExpression validHash(QStringLiteral("^[0-9a-fA-F]{32}$"));
        if (usableUrls(source).isEmpty() ||
            (!hash.isEmpty() && !validHash.match(hash).hasMatch())) {
            logCatalogRefresh(
                "locator-no-replacement", id,
                {{"url_count", usableUrls(source).size()},
                 {"valid_hash", validHash.match(hash).hasMatch()},
                 {"same_hash", hash.compare(m_catalogHash, Qt::CaseInsensitive) == 0}});
            failCatalogRefresh(tr("播放地址响应不完整"));
            return;
        }
        if (hash.isEmpty() || hash.compare(m_catalogHash, Qt::CaseInsensitive) == 0) {
            // The empty selector is normalized to 128 by the authorized tracker.
            // Keep the complete ephemeral source (backup URLs and loudness), but
            // let selected effect candidates run first. Never invent new rights.
            m_recoveredCatalogSource = source;
            m_recoveredCatalogSource.insert("quality", "standard");
            m_recoveredCatalogSource.insert("effect", "none");
            for (const auto &key : {"loudness", "peak", "gain"})
                if (!source.value(key).isNull() && !source.value(key).isUndefined())
                    m_catalogLoudness[key] = source.value(key);
            logCatalogRefresh("locator-recovered", id, {{"url_count", usableUrls(source).size()}});
            tryStart();
            return;
        }
        // Preserve the playlist/queue identity. Only this resolver's catalog
        // resource changes, and no signed locator URL is retained or published.
        m_catalogHash = hash;
        logCatalogRefresh("locator-replaced", id);
        m_privileges = {};
        m_waitingPrivileges = true;
        m_privilegeTimer.start();
        m_privilegeRequest = m_api.songPrivileges({{m_catalogHash, m_track.albumId}});
        logTiming("privileges_started", m_privilegeRequest);
        logCatalogRefresh("rights-start", m_privilegeRequest);
        if (!m_privilegeRequest) {
            logCatalogRefresh("rights-not-started", 0, {}, true);
            m_waitingPrivileges = false;
            tryStart();
        }
        return;
    }
    if (id && id == m_loudnessRequest) {
        m_loudnessRequest = 0;
        const auto volume = QJsonDocument::fromJson(bytes).object();
        for (const auto &key : {"loudness", "peak", "gain"})
            m_cloudPending[key] = volume.value(key);
        publish(m_cloudPending, "cloud");
        m_cloudPending = {};
        return;
    }
    if (m_videoRequests.contains(id)) {
        const auto ordinal = m_videoRequests.take(id);
        auto source = QJsonDocument::fromJson(bytes).object();
        source["urls"] = QJsonArray{source.value("url")};
        m_videoResults[ordinal] = usableUrls(source);
        nextMvUrl();
        return;
    }
    if (id && id == m_cloudRequest) {
        m_cloudRequest = 0;
        const auto source = QJsonDocument::fromJson(bytes).object();
        if (usableUrls(source).isEmpty()) {
            if (!m_catalogStarted)
                startCatalog();
            else
                finishFailure();
        } else
            publishCloud(source);
        return;
    }
    if (id && id == m_mvRequest) {
        m_mvRequest = 0;
        const auto videos = QJsonDocument::fromJson(bytes).array();
        m_mvCandidates = mvAudioCandidates(videos);
        m_mvHashes.clear();
        m_mvUrlIndex = m_mvProbeIndex = 0;
        for (const auto &candidate : m_mvCandidates)
            m_mvHashes.append(candidate.toObject().value("hash").toString());
        if (m_mvHashes.isEmpty()) {
            const bool allShort =
                !videos.isEmpty() && std::all_of(videos.begin(), videos.end(), [](const auto &v) {
                    const auto shortCode =
                        v.toObject().value("audio_fallback_facts").toObject().value("short_code");
                    return shortCode.isDouble() && shortCode.toInt() != 0;
                });
            m_mvError = allShort ? tr("关联视频均被平台标记为短视频，未找到可用 MV")
                                 : tr("未找到符合条件的曲库 MV");
            finishFailure();
        } else
            nextMvUrl();
        return;
    }
    if (id && id == m_roomRequest) {
        m_roomRequest = 0;
        auto source = QJsonDocument::fromJson(bytes).object();
        QJsonArray usable;
        const QRegularExpression privateFormat(QStringLiteral("\\.(?:kgs|kgm|kgma|kgg|vpr)$"),
                                               QRegularExpression::CaseInsensitiveOption);
        for (const auto &value : source.value("urls").toArray()) {
            const auto url = QUrl(value.toString());
            if ((url.scheme() == "http" || url.scheme() == "https") &&
                !privateFormat.match(QUrl::fromPercentEncoding(url.path().toUtf8())).hasMatch())
                usable.append(value);
        }
        if (usable.isEmpty()) {
            startCatalog();
            return;
        }
        source.insert("urls", usable);
        source.insert("backup_urls", QJsonArray{});
        source.insert("gain", source.value("volume_gain"));
        source.insert("peak", source.value("volume_peak"));
        m_active = false;
        m_roomResolved = true;
        emit resolved(m_track, {}, source, false, QStringLiteral("standard"));
        return;
    }
    if (id && id == m_privilegeRequest) {
        m_privilegeRequest = 0;
        const auto resources = QJsonDocument::fromJson(bytes).array();
        if (!resources.isEmpty()) {
            const auto resource = resources.first().toObject();
            if (resource.value("hash").toString().compare(m_catalogHash, Qt::CaseInsensitive) ==
                0) {
                m_privileges = resource;
                if (resource.value("song_id").toInteger() > 0)
                    m_track.songId = quint64(resource.value("song_id").toInteger());
                if (const auto album = resource.value("album_id").toString().toULongLong())
                    m_track.albumId = album;
                const auto cover =
                    resource.value("primary").toObject().value("cover_url").toString();
                if (!cover.isEmpty())
                    m_track.cover = cover;
            }
        }
        m_waitingPrivileges = false;
        if (m_catalogRefreshTried) {
            QJsonObject facts{{"matched", !m_privileges.isEmpty()},
                              {"variant_count", m_privileges.value("variants").toArray().size()}};
            if (const auto code = m_privileges.value("resource_error"); code.isDouble())
                facts.insert("resource_error", code);
            logCatalogRefresh("rights-ready", id, facts);
        }
        const auto generation = m_generation;
        emit privilegesReady(m_track, m_privileges);
        if (generation == m_generation)
            tryStart();
    } else if (id && id == m_sourceRequest) {
        m_sourceRequest = 0;
        const auto source = QJsonDocument::fromJson(bytes).object();
        for (const auto &key : {"loudness", "peak", "gain"})
            if (!source.value(key).isNull() && !source.value(key).isUndefined())
                m_catalogLoudness[key] = source.value(key);
        if (usableUrls(source).isEmpty()) {
            m_lastError = tr("播放地址响应不完整");
            requestSource();
            return;
        }
        const auto candidate = m_candidates.value(m_candidateIndex);
        publish(source, "catalog",
                PlaybackSourcePlan::sourceQuality(source, candidate, m_privileges));
    }
}
void PlaybackSourceRequest::fail(quint64 id, const QByteArray &bytes)
{
    if (m_revision != m_api.sessionRevision())
        return;
    if (id && id == m_privilegeRequest && m_privilegeTimer.isValid()) {
        logTiming("privileges_failed", id, m_privilegeTimer.elapsed());
        m_privilegeTimer.invalidate();
    }
    if (id && id == m_sourceRequest && m_candidateTimer.isValid()) {
        logTiming("candidate_failed", id, m_candidateTimer.elapsed());
        m_candidateTimer.invalidate();
    }
    if (id &&
        (id == m_catalogRefreshRequest || (m_catalogRefreshTried && id == m_privilegeRequest))) {
        QJsonObject facts;
        if (const auto code = QJsonDocument::fromJson(bytes).object().value("code");
            code.isDouble())
            facts.insert("code", code);
        logCatalogRefresh(id == m_catalogRefreshRequest ? "locator-failed" : "rights-failed", id,
                          facts, true);
    }
    if (id && id == m_catalogRefreshRequest) {
        m_catalogRefreshRequest = 0;
        failCatalogRefresh(ApiClient::errorMessage(bytes, tr("获取歌曲播放地址失败")));
        return;
    }
    if (id && id == m_loudnessRequest) {
        m_loudnessRequest = 0;
        publish(m_cloudPending, "cloud");
        m_cloudPending = {};
        return;
    }
    if (m_videoRequests.contains(id)) {
        m_videoRequests.remove(id);
        nextMvUrl();
        return;
    }
    if (id && id == m_cloudRequest) {
        m_cloudRequest = 0;
        if (!m_catalogStarted)
            startCatalog();
        else
            finishFailure();
        return;
    }
    if (id && id == m_mvRequest) {
        m_mvRequest = 0;
        m_mvError = tr("曲库 MV 查询失败，请稍后重试");
        finishFailure();
        return;
    }
    if (id && id == m_roomRequest) {
        m_roomRequest = 0;
        startCatalog();
        return;
    }
    if (id && id == m_privilegeRequest) {
        m_privilegeRequest = 0;
        m_waitingPrivileges = false;
        const auto generation = m_generation;
        emit privilegesReady(m_track, m_privileges);
        if (generation == m_generation)
            tryStart();
    } else if (id && id == m_sourceRequest) {
        m_sourceRequest = 0;
        m_lastError = ApiClient::errorMessage(bytes, tr("获取歌曲播放地址失败"));
        requestSource();
    }
}
} // namespace EchoMusic

QStringList EchoMusic::PlaybackSourceRequest::usableUrls(const QJsonObject &source)
{
    QStringList result;
    for (const auto &key : {"urls", "backup_urls"})
        for (const auto &v : source.value(key).toArray()) {
            const auto text = v.toString().trimmed();
            const QUrl url(text);
            if ((url.scheme() == "http" || url.scheme() == "https" || url.scheme() == "file" ||
                 QFileInfo(text).isAbsolute()) &&
                !result.contains(text))
                result.append(text);
        }
    return result;
}
void EchoMusic::PlaybackSourceRequest::publish(QJsonObject source, const QString &kind,
                                               const QString &quality)
{
    m_candidatesForScoring = {};
    m_catalogUrls.clear();
    if ((kind == "catalog" || (m_network && kind == "cloud")) &&
        source.value("source_kind").toString(kind) == kind) {
        QStringList urls;
        for (const auto &item : source.value("sources").toArray()) {
            const auto url = item.toObject().value("url").toString();
            if (!urls.contains(url))
                urls.append(url);
        }
        for (const auto &url : usableUrls(source))
            if (!urls.contains(url))
                urls.append(url);
        if (kind == "catalog")
            m_catalogUrls = urls;
        if (m_network)
            m_candidatesForScoring = {m_network, urls};
        if (m_network && m_affinity->shouldWait(m_candidatesForScoring)) {
            // The first completion wins. Cancellation destroys both connections,
            // while a timeout still lets the original probe participate in scoring.
            auto *timer = new QTimer(this);
            m_ranking = timer;
            timer->setSingleShot(true);
            const auto resume = [this, timer, source, kind, quality] {
                if (m_ranking != timer)
                    return;
                m_ranking = nullptr;
                timer->stop();
                timer->deleteLater();
                if (m_revision == m_api.sessionRevision())
                    transform(source, kind, quality);
            };
            connect(timer, &QTimer::timeout, timer, resume);
            connect(m_affinity, &DomainAffinity::networkReady, timer, resume);
            timer->start(150);
            return;
        }
    }
    transform(source, kind, quality);
}
// Apply the device declaration after ranking and source hooks. Keep the signed
// strings and stream selectors intact, including when only a backup matches.
static bool keepSupportedCatalogUrls(QJsonObject &source, const QStringList &formats)
{
    if (formats.isEmpty())
        return true;
    bool found = false;
    for (const auto key : {"sources", "urls", "backup_urls"}) {
        if (!source.contains(key))
            continue;
        QJsonArray accepted;
        for (const auto &entry : source.value(key).toArray()) {
            const auto text =
                entry.isObject() ? entry.toObject().value("url").toString() : entry.toString();
            const auto url = QUrl(text.trimmed());
            if (url.isValid() &&
                (url.scheme() == "http" || url.scheme() == "https" || url.isLocalFile() ||
                 QDir::isAbsolutePath(text)) &&
                formats.contains(QFileInfo(url.path()).suffix().toLower()))
                accepted.append(entry);
        }
        found = found || !accepted.isEmpty();
        source.insert(key, accepted);
    }
    return found;
}
void EchoMusic::PlaybackSourceRequest::transform(QJsonObject source, const QString &kind,
                                                 const QString &quality)
{
    source.insert("source_kind", source.value("source_kind").toString(kind));
    if (m_affinity)
        m_affinity->rank(m_candidatesForScoring, source);
    source.insert("quality", source.value("quality").toString(quality));
    const QStringList effects{"none",      "piano",   "vocal",  "accompaniment",
                              "subwoofer", "ancient", "surnay", "dj"};
    const auto nativeEffect = kind == "catalog" ? m_candidates.value(m_candidateIndex).effect
                                                : ApiClient::SoundEffect::None;
    source.insert("effect",
                  source.value("effect").toString(effects.value(int(nativeEffect), "none")));
    const auto complete = [this, kind, quality](QJsonObject candidate) {
        m_extensionJob = nullptr;
        if (kind == "catalog" && !candidate.isEmpty() && m_outputFormats &&
            !keepSupportedCatalogUrls(candidate, m_outputFormats())) {
            m_lastError = tr("没有适合当前投放设备的音频格式");
            requestSource();
            return;
        }
        if (candidate.isEmpty()) {
            if (kind == "catalog")
                requestSource();
            else if (kind == "cloud" && !m_catalogStarted)
                startCatalog();
            else
                finishFailure();
            return;
        }
        logTiming("source_ready", 0, -1, usableUrls(candidate).size());
        m_active = false;
        m_kind = kind;
        if (candidate.value("source_kind") != kind)
            m_candidatesForScoring = {};
        const auto fallback = candidate.value("effect").toString("none") !=
                              extensionContext().value("effect").toString();
        const auto actualQuality = candidate.value("quality").toString(quality);
        // Keep the plugin source contract's empty quality, while preventing UI
        // presentation from falling back to the requested quality as a fact.
        emit resolved(m_track, m_privileges, candidate, fallback,
                      actualQuality.isEmpty() ? QStringLiteral("unknown") : actualQuality);
    };
    if (m_extensions && (kind == "catalog" || kind == "cloud"))
        m_extensionJob = m_extensions->transform(kind, extensionContext(), source, this, complete);
    else
        complete(source);
}
void EchoMusic::PlaybackSourceRequest::startCloud()
{
    if (m_revision != m_api.sessionRevision()) {
        cancel();
        return;
    }
    if (m_cloudTried) {
        if (!m_catalogStarted)
            startCatalog();
        else
            finishFailure();
        return;
    }
    if (m_cloud && m_cloud->source(m_track).isEmpty() && m_cloud->loading()) {
        m_waitingCloud = true;
        return;
    }
    m_waitingCloud = false;
    m_cloudTried = true;
    const auto source = m_cloud ? m_cloud->source(m_track)
                                : m_track.catalogMetadata.value("cloud_source").toObject();
    if (source.isEmpty()) {
        if (!m_catalogStarted)
            startCatalog();
        else
            finishFailure();
        return;
    }
    if (m_affinity)
        m_network = m_affinity->prefetch();
    m_cloudRequest = m_api.cloudSource(source);
    if (!m_cloudRequest) {
        if (!m_catalogStarted)
            startCatalog();
        else
            finishFailure();
    }
}
void EchoMusic::PlaybackSourceRequest::finishFailure()
{
    if (m_extensions && !m_finalTried && !m_mvTried) {
        m_finalTried = true;
        runExtension("final-fallback", [this] { finishFailure(); });
        return;
    }
    logTiming("source_failed");
    m_active = false;
    m_exhausted = true;
    m_waitingCloud = false;
    emit failed(m_mvTried && m_kind != "mv"
                    ? (m_mvError.isEmpty() ? tr("曲库 MV 音频片源均无法播放") : m_mvError)
                : m_lastError.isEmpty() ? tr("获取歌曲播放地址失败")
                                        : m_lastError);
}
bool EchoMusic::PlaybackSourceRequest::continueAfterFailure()
{
    if (!m_context || m_active || m_exhausted || m_kind == "mv" ||
        m_revision != m_api.sessionRevision())
        return false;
    m_active = true;
    if (m_roomResolved) {
        m_roomResolved = false;
        startCatalog();
    } else if (m_kind == "plugin") {
        if (m_pluginStage == "before-catalog")
            startCatalog();
        else if (m_pluginStage == "after-catalog")
            startCloud();
        else
            finishFailure();
    } else if (m_kind == "cloud") {
        if (!m_catalogStarted)
            startCatalog();
        else
            finishFailure();
    } else
        requestSource();
    return true;
}
QStringList EchoMusic::PlaybackSourceRequest::mvHashes(const QJsonArray &videos)
{
    QStringList hashes;
    for (const auto &source : mvAudioCandidates(videos))
        hashes.append(source.toObject().value("hash").toString());
    return hashes;
}
bool EchoMusic::PlaybackSourceRequest::tryMv(const PlaybackTrack &track)
{
    if (m_active || m_preloading || m_mvTried || m_kind == "mv" || !track.localPath.isEmpty())
        return false;
    m_mvTried = true;
    m_context = true;
    m_track = track;
    m_revision = m_api.sessionRevision();
    if (!track.songId)
        return false;
    m_active = true;
    m_mvRequest = m_api.songMv(track.songId);
    if (!m_mvRequest) {
        m_active = false;
        return false;
    }
    return true;
}
void EchoMusic::PlaybackSourceRequest::nextMvUrl()
{
    // Resolve only two video URLs at once. The bounded candidate set is plain
    // metadata; no video data or per-candidate decoder is retained here.
    while (!m_mvHashes.isEmpty() && m_videoRequests.size() < 2) {
        const auto hash = m_mvHashes.takeFirst();
        const auto ordinal = m_mvUrlIndex++;
        const auto id = m_api.videoUrl(hash);
        if (id)
            m_videoRequests.insert(id, ordinal);
    }
    if (!m_videoRequests.isEmpty())
        return;
    for (auto it = m_videoResults.cbegin(); it != m_videoResults.cend(); ++it) {
        auto candidate = m_mvCandidates[it.key()].toObject();
        candidate.insert("urls", QJsonArray::fromStringList(it.value()));
        m_mvCandidates[it.key()] = candidate;
    }
    m_videoResults.clear();
    m_mvProbeIndex = 0;
    if (!m_native) {
        publishMv();
        return;
    }
    m_mvProbeBudget.start(4000);
    probeNextMv();
}
void EchoMusic::PlaybackSourceRequest::cancelMvProbe()
{
    m_mvProbeBudget.stop();
    const auto id = std::exchange(m_mvProbe, 0);
    if (m_native && id)
        m_native->cancel(id);
}
void EchoMusic::PlaybackSourceRequest::probeNextMv()
{
    while (m_mvProbeIndex < m_mvCandidates.size()) {
        const auto urls = m_mvCandidates[m_mvProbeIndex].toObject().value("urls").toArray();
        if (m_native && !urls.isEmpty()) {
            m_mvProbe = m_native->submit(NativeBridge::AudioHeaders, urls.first(), m_generation);
            if (m_mvProbe)
                return;
        }
        ++m_mvProbeIndex;
    }
    publishMv();
}
void EchoMusic::PlaybackSourceRequest::publishMv()
{
    cancelMvProbe();
    if (!m_active || m_revision != m_api.sessionRevision())
        return;
    const auto selected = rankedMvAudioSources(m_mvCandidates);
    if (!selected.isEmpty()) {
        // Native stream facts only: keep diagnosis useful without persisting
        // signed URLs, song identity or the full candidate response.
        const QJsonObject facts{{"stage", "mv-audio-selected"},
                                {"candidates", m_mvCandidates.size()},
                                {"audio", selected.first().toObject().value("audio")}};
        qCInfo(playbackSourceLog).noquote() << QJsonDocument(facts).toJson(QJsonDocument::Compact);
    }
    QJsonArray sources;
    m_mvUrls = {};
    for (const auto &value : selected) {
        const auto candidate = value.toObject();
        const auto audio = candidate.value("audio").toObject();
        for (const auto &url : candidate.value("urls").toArray()) {
            if (m_mvUrls.contains(url))
                continue;
            m_mvUrls.append(url);
            sources.append(
                QJsonObject{{"url", url}, {"audioTrackId", audio.value("id")}, {"audio", audio}});
        }
    }
    m_mvCandidates = {};
    if (m_mvUrls.isEmpty()) {
        m_mvError = tr("曲库 MV 播放地址获取失败");
        finishFailure();
        return;
    }
    publish({{"urls", m_mvUrls}, {"sources", sources}, {"backup_urls", QJsonArray{}}}, "mv");
}
void EchoMusic::PlaybackSourceRequest::publishCloud(const QJsonObject &source)
{
    auto resolved = source;
    for (auto it = m_catalogLoudness.begin(); it != m_catalogLoudness.end(); ++it)
        resolved[it.key()] = it.value();
    if (m_normalize && m_catalogLoudness.isEmpty() && !m_catalogHash.isEmpty()) {
        m_cloudPending = resolved;
        m_loudnessRequest = m_api.playbackSource(m_catalogHash, m_track.albumId, m_track.songId,
                                                 ApiClient::PlaybackQuality::Automatic);
        if (m_loudnessRequest)
            return;
    }
    publish(resolved, "cloud");
}
void EchoMusic::PlaybackSourceRequest::disableMv()
{
    if (!m_mvRequest && m_videoRequests.isEmpty() && !m_mvProbeBudget.isActive())
        return;
    cancelMvProbe();
    m_mvCandidates = {};
    const auto requests = std::exchange(m_videoRequests, {});
    for (auto id : requests.keys())
        m_api.cancel(id);
    m_videoResults.clear();
    for (auto *id : {&m_mvRequest, &m_loudnessRequest}) {
        const auto pending = std::exchange(*id, 0);
        if (pending)
            m_api.cancel(pending);
    }
    m_mvHashes.clear();
    m_mvUrls = {};
    finishFailure();
}
bool EchoMusic::PlaybackSourceRequest::mediaError(const QJsonObject &event)
{
    const auto code = event.value("error_code").toString();
    if (!code.isEmpty())
        return code == "decode" || code == "network";
    const auto message = event.value("message").toString();
    if (message.contains(
            QRegularExpression("superseded|cancelled|stale|output|device|dsp|filter|seek",
                               QRegularExpression::CaseInsensitiveOption)))
        return false;
    return message.contains(QRegularExpression("decode|invalid "
                                               "data|unsupported.*(codec|format)|(open|load).*?("
                                               "audio|media|source)|network|HTTP|timed out",
                                               QRegularExpression::CaseInsensitiveOption));
}

void EchoMusic::PlaybackSourceRequest::ensureCatalogRights(const PlaybackTrack &track)
{
    if (m_active || m_privilegeRequest)
        return;
    if (!hasContext(track)) {
        m_privileges = {};
        m_track = track;
        m_revision = m_api.sessionRevision();
        const auto cloud = track.catalogMetadata.value("cloud_source").toObject();
        m_catalogHash = track.catalogMetadata.value("source_kind").toString() == "cloud"
                            ? cloud.value("hash_std").toString()
                            : track.hash;
    }
    if (m_catalogHash.isEmpty() || !m_privileges.isEmpty())
        return;
    m_membership.ensure();
    m_waitingPrivileges = true;
    m_privilegeRequest = m_api.songPrivileges({{m_catalogHash, track.albumId}});
    if (!m_privilegeRequest)
        m_waitingPrivileges = false;
}

QVariantMap EchoMusic::PlaybackSourceRequest::extensionContext() const
{
    return {{"track",
             QVariantMap{
                 {"id", m_track.id},
                 {"hash", m_track.hash},
                 {"title", m_track.title},
                 {"artist", m_track.artist},
                 {"album", m_track.album},
                 {"cover", m_track.cover},
                 {"albumId", QString::number(m_track.albumId)},
                 {"songId", QString::number(m_track.songId)},
                 {"durationMs", double(m_track.durationMs)},
                 {"data", m_track.catalogMetadata.value("plugin_data").toObject().toVariantMap()},
                 {"sourceId", m_track.catalogMetadata.value("plugin_source").toString()}}},
            {"quality", PlaybackSourcePlan::qualityKey(m_quality)},
            {"effect", QStringList{"none", "piano", "vocal", "accompaniment", "subwoofer",
                                   "ancient", "surnay", "dj"}
                           .value(int(m_effect), "none")},
            {"forceReload", m_forceReload},
            {"preloading", m_preloading}};
}
void EchoMusic::PlaybackSourceRequest::runExtension(const QString &stage,
                                                    std::function<void()> fallback)
{
    const auto generation = m_generation;
    m_extensionJob = m_extensions->resolve(
        stage, extensionContext(), this,
        [this, generation, stage, fallback = std::move(fallback)](QJsonObject source) {
            if (generation != m_generation || m_revision != m_api.sessionRevision())
                return;
            m_extensionJob = nullptr;
            if (source.isEmpty()) {
                fallback();
                return;
            }
            m_candidatesForScoring = {};
            m_pluginStage = stage;
            m_kind = "plugin";
            m_active = false;
            if (!source.contains("duration_ms") || source.value("duration_ms").toDouble() <= 0)
                source["duration_ms"] = double(m_track.durationMs);
            const auto effect = source.value("effect").toString("none");
            emit resolved(m_track, m_privileges, source,
                          effect != extensionContext().value("effect").toString(),
                          source.value("quality").toString());
        });
}
void EchoMusic::PlaybackSourceRequest::afterCatalog()
{
    if (m_extensions && !m_afterTried) {
        m_afterTried = true;
        runExtension("after-catalog", [this] { startCloud(); });
    } else
        startCloud();
}

void EchoMusic::PlaybackSourceRequest::logTiming(const char *stage, quint64 request, qint64 phaseMs,
                                                 int urlCount) const
{
    if (!m_resolutionTimer.isValid() || !playbackSourceLog().isInfoEnabled())
        return;
    QJsonObject facts{
        {"stage", QString::fromLatin1(stage)}, {"generation", qint64(m_generation)},
        {"session", qint64(m_revision)},       {"request", qint64(request)},
        {"preloading", m_preloading},          {"elapsed_ms", m_resolutionTimer.elapsed()},
        {"candidate", m_candidateIndex}};
    if (phaseMs >= 0)
        facts.insert("phase_ms", phaseMs);
    if (urlCount >= 0)
        facts.insert("url_count", urlCount);
    qCInfo(playbackSourceLog).noquote() << QJsonDocument(facts).toJson(QJsonDocument::Compact);
}
