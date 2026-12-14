#include "PlaybackResume.h"
#include <QDateTime>
#include <QTimer>
namespace EchoMusic
{
namespace
{
const QStringList kinds = {"album", "audiobook", "artist", "playlist"};
QString scope(const QString &source, const PlaybackTrack &track)
{
    const auto kind = source.section(':', 1, 1), id = source.section(':', 2);
    if (source.startsWith("queue:") && kinds.contains(kind) && !id.isEmpty()) {
        if ((kind == "album" || kind == "audiobook") && track.albumId &&
            QString::number(track.albumId) != id)
            return "single:" + track.stableKey();
        if (kind == "artist") {
            const auto artists = track.catalogMetadata["artist_refs"].toArray();
            if (!artists.isEmpty() &&
                !std::any_of(artists.begin(), artists.end(), [&](const QJsonValue &v) {
                    return v.toObject()["id"].toVariant().toString() == id;
                }))
                return "single:" + track.stableKey();
        }
        return source;
    }
    return "single:" + track.stableKey();
}
} // namespace
PlaybackResume::PlaybackResume(PlaybackPreferences &preferences) : m_preferences(preferences)
{
    connect(&preferences, &PlaybackPreferences::changed, this, [this] {
        if (m_enabled != m_preferences.rememberProgress())
            reload();
    });
}
void PlaybackResume::attach(PlaybackRepository *repository, quint64 account)
{
    if (m_repository)
        disconnect(m_repository, nullptr, this, nullptr);
    m_repository = repository;
    connect(repository, &PlaybackRepository::resumeLoaded, this,
            [this](quint64 user, quint64 generation, const QJsonArray &rows) {
                if (user != m_account || generation != m_generation || !m_enabled)
                    return;
                for (const auto &value : rows) {
                    const auto record = value.toObject();
                    const auto key = record["key"].toString();
                    if (key.isEmpty() || m_records.contains(key) ||
                        record["track"].toString().isEmpty())
                        continue;
                    m_records.insert(key, record);
                    if (record["kind"].toString() != "single")
                        m_order.append(key);
                }
                project();
                ++m_revision;
                emit changed();
                emit recordsLoaded();
            });
    switchAccount(account);
}
void PlaybackResume::switchAccount(quint64 account)
{
    m_account = account;
    reload();
}
void PlaybackResume::reload()
{
    ++m_generation;
    m_enabled = m_preferences.rememberProgress();
    m_order.clear();
    m_records.clear();
    m_detached.clear();
    emit dismissed();
    cancelLocate();
    project();
    ++m_revision;
    emit changed();
    if (m_repository && m_enabled)
        m_repository->loadResume(m_account, m_generation);
}
void PlaybackResume::project()
{
    beginResetModel();
    m_visible.clear();
    for (const auto &key : std::as_const(m_order))
        if (key.section(':', 1, 1) == m_kind)
            m_visible.append(key);
    endResetModel();
    emit countChanged();
}
void PlaybackResume::setKind(const QString &kind)
{
    if (m_kind == kind || !kinds.contains(kind))
        return;
    m_kind = kind;
    project();
    emit kindChanged();
}
QVariant PlaybackResume::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= count() || role != Qt::UserRole + 1)
        return {};
    return m_records.value(m_visible[index.row()]).toVariantMap();
}
QVariantList PlaybackResume::cards(const QString &source, const QString &keyword) const
{
    QVariantList cards;
    if (!m_enabled)
        return cards;
    if (!source.isEmpty()) {
        if (m_records.contains(source))
            cards.append(m_records.value(source).toVariantMap());
        return cards;
    }
    const auto needle = keyword.trimmed();
    if (needle.isEmpty())
        return cards;
    for (const auto &key : m_order) {
        const auto row = m_records.value(key);
        const auto matches = [&needle](const QString &value) {
            return !value.isEmpty() && (value.contains(needle, Qt::CaseInsensitive) ||
                                        needle.contains(value, Qt::CaseInsensitive));
        };
        if (matches(row["name"].toString()) || matches(row["title"].toString())) {
            cards.append(row.toVariantMap());
            if (cards.size() == 7)
                break;
        }
    }
    return cards;
}
QVariantList PlaybackResume::playbackCards(const QString &albumId, const QVariantList &artists,
                                           const QString &queue) const
{
    QVariantList result;
    if (!m_enabled)
        return result;
    // A track can occur in many playlists. Only the active queue identifies a playlist.
    QSet<QString> artistIds;
    for (const auto &artist : artists) {
        const auto id = artist.toMap().value("id").toString();
        if (!id.isEmpty())
            artistIds.insert(id);
    }
    const auto append = [&](const QString &key) {
        const auto record = m_records.value(key);
        if (result.size() < 7 && record["position"].toInteger() > 0)
            result.append(record.toVariantMap());
    };
    if (!albumId.isEmpty()) {
        append("queue:audiobook:" + albumId);
        append("queue:album:" + albumId);
    }
    if (!artistIds.isEmpty()) {
        for (const auto &key : m_order) {
            if (key.startsWith("queue:artist:") && artistIds.contains(key.section(':', 2)))
                append(key);
            if (result.size() == 7)
                break;
        }
    }
    if (queue.startsWith("queue:playlist:"))
        append(queue);
    return result;
}
qint64 PlaybackResume::start(const QString &source, const PlaybackTrack &track)
{
    if (!m_enabled)
        return -1;
    const auto key = scope(source, track);
    // A new start retires the previous occurrence, including its removal guard.
    m_detached.clear();
    const auto record = m_records.value(key);
    if (record["track"].toString() != track.id || record["duration"].toInteger() < 30000)
        return -1;
    const auto pos = record["position"].toInteger();
    if (pos < 4000 || pos >= record["duration"].toInteger() - 1000 ||
        (track.durationMs && pos >= qint64(track.durationMs) - 1000))
        return -1;
    return pos - 3000;
}
void PlaybackResume::checkpoint(const QString &source, const QString &title,
                                const PlaybackTrack &track, qint64 position, qint64 duration)
{
    if (!m_enabled || !m_repository || track.id.isEmpty() || position < 1000 || duration < 30000)
        return;
    const auto key = scope(source, track);
    if (m_detached.contains(key))
        return;
    const bool single = key.startsWith("single:");
    const auto kind = single ? QStringLiteral("single") : key.section(':', 1, 1);
    const auto old = m_records.value(key);
    if (old["track"].toString() == track.id &&
        qAbs(old["position"].toInteger() - position) < 3000 &&
        qAbs(old["duration"].toInteger() - duration) < 1000 &&
        (position >= duration - 1000) == (old["position"].toInteger() >= duration - 1000))
        return;
    if (kind == "audiobook")
        forget("queue:album:" + key.section(':', 2));
    const QJsonObject record{{"key", key},
                             {"name", single ? QString() : title},
                             {"kind", kind},
                             {"track", track.id},
                             {"title", single ? QString() : track.title},
                             {"cover", single ? QString() : track.cover},
                             {"position", qMin(position, duration)},
                             {"duration", duration},
                             {"updated", QDateTime::currentMSecsSinceEpoch()}};
    m_repository->updateResume(m_account, key, record);
    m_records.insert(key, record);
    if (single) {
        if (m_records.size() - m_order.size() > 1000) {
            auto oldest = m_records.end();
            for (auto it = m_records.begin(); it != m_records.end(); ++it)
                if (it.key().startsWith("single:") &&
                    (oldest == m_records.end() ||
                     (*it)["updated"].toInteger() < (*oldest)["updated"].toInteger()))
                    oldest = it;
            if (oldest != m_records.end())
                m_records.erase(oldest);
        }
        return;
    }
    m_order.removeOne(key);
    m_order.prepend(key);
    if (old.isEmpty()) {
        int total = 0;
        for (const auto &entry : std::as_const(m_order))
            if (entry.section(':', 1, 1) == kind && ++total > 1000) {
                const auto victim = entry;
                m_order.removeOne(victim);
                m_records.remove(victim);
                break;
            }
    }
    if (m_kind == kind) {
        if (m_visible.value(0) == key)
            emit dataChanged(index(0), index(0));
        else
            project();
    }
    ++m_revision;
    emit changed();
}
void PlaybackResume::forget(const QString &key)
{
    if (!m_records.remove(key))
        return;
    if (m_repository)
        m_repository->updateResume(m_account, key, {});
    if (m_detached.size() < 5000)
        m_detached.insert(key);
    if (key == m_target)
        cancelLocate();
    m_order.removeOne(key);
    if (m_visible.contains(key))
        project();
    ++m_revision;
    emit changed();
}
void PlaybackResume::locate(const QString &key)
{
    if (!m_enabled || !m_records.contains(key))
        return;
    emit dismissed();
    m_target = key;
    m_targetTrack = m_records.value(key)["track"].toString();
    const auto ticket = ++m_ticket;
    emit targetChanged();
    QTimer::singleShot(6000, this, [this, ticket] {
        if (ticket != m_ticket)
            return;
        cancelLocate();
        emit notFound();
    });
}
void PlaybackResume::cancelLocate()
{
    ++m_ticket;
    m_target.clear();
    m_targetTrack.clear();
    emit targetChanged();
}
bool PlaybackResume::located(const QString &key)
{
    if (key.isEmpty() || key != m_target)
        return false;
    cancelLocate();
    return m_preferences.resumeOptions()["autoPlay"].toBool();
}
} // namespace EchoMusic
