#include "PersonalFmClientPlaylist.h"
#include <QHash>
#include <QSet>
#include <algorithm>

namespace EchoMusic::PersonalFmClientPlaylist
{
namespace
{
constexpr qint64 WeekBase = 1514736000000, WeekMs = 604800000;
qint64 positive(const QJsonValue &v)
{
    return qMax<qint64>(0, v.isString() ? v.toString().toLongLong() : v.toInteger());
}
QString hashOf(const QJsonObject &entry)
{
    return entry.value("hash").toString().trimmed().toLower();
}
struct Item
{
    QString hash;
    qint64 time = 0, mix = 0;
    int category = 1, count = 1, flags = 0;
    quint32 source = 0;
};
void append(QJsonArray &out, QList<Item> items, int limit)
{
    std::stable_sort(items.begin(), items.end(),
                     [](const auto &a, const auto &b) { return a.time > b.time; });
    for (int i = 0; i < qMin(limit, int(items.size())); ++i) {
        const auto &item = items[i];
        const auto week = item.time <= WeekBase ? 0 : (item.time - WeekBase + WeekMs - 1) / WeekMs;
        QJsonObject value{{"A", item.category}, {"T", week},      {"C", item.count},
                          {"f", item.flags},    {"h", item.hash}, {"s", qint64(item.source)}};
        if (item.mix > 0)
            value.insert("m", item.mix);
        out.append(value);
    }
}
} // namespace
QJsonObject collectFact(const QJsonObject &entry)
{
    const auto song = entry.value("song").toObject();
    if (!song.value("local_path").toString().isEmpty() ||
        !entry.value("metadata").toObject().value("plugin_source").toString().isEmpty() ||
        !song.value("metadata").toObject().value("plugin_source").toString().isEmpty())
        return {};
    const auto hash = hashOf(song);
    if (hash.isEmpty())
        return {};
    auto collected = positive(entry.value("collected_at_seconds"));
    if (collected > 0 && collected < 1000000000000LL)
        collected *= 1000;
    return {
        {"hash", hash}, {"mixsong_id", positive(song.value("id"))}, {"collected_at_ms", collected}};
}
quint32 historySource(const QString &key)
{
    if (key == "queue:favorites")
        return 16;
    if (key.startsWith("search:"))
        return 1;
    if (key.startsWith("queue:history"))
        return 8;
    if (key == "fm/personal")
        return 128;
    if (key == "queue:daily-recommend" || key.startsWith("queue:daily-recommend:"))
        return 256;
    if (key.startsWith("queue:album:") || key.startsWith("queue:artist:") ||
        key.startsWith("queue:ranking:"))
        return 512;
    if (key.startsWith("queue:playlist:"))
        return 2048;
    if (key == "queue:home-discover" || key == "queue:free-listen" ||
        key.startsWith("queue:home:style-recommend:") || key.startsWith("queue:recommendation"))
        return 4096;
    if (key.startsWith("queue:cloud") || key.startsWith("queue:purchased"))
        return 4;
    return 0;
}
QJsonArray build(const QJsonArray &playlists, const QJsonArray &history, const QJsonArray &garbage,
                 qint64 now, const std::optional<QJsonArray> &likedTracks)
{
    QList<Item> collects, plays, dislikes;
    QHash<QString, int> collectIndex, playIndex, garbageIndex;
    QJsonArray sources;
    QSet<QString> memberships;
    std::optional<QJsonObject> cachedLiked;
    for (const auto &value : playlists) {
        const auto list = value.toObject();
        if (!list.value("liked").toBool())
            sources.append(list);
        else if (!cachedLiked)
            cachedLiked = list;
    }
    if (likedTracks)
        sources.append(
            QJsonObject{{"key", "live-liked"}, {"liked", true}, {"tracks", *likedTracks}});
    else if (cachedLiked)
        sources.append(*cachedLiked);
    for (const auto &value : sources) {
        const auto list = value.toObject();
        for (const auto &raw : list.value("tracks").toArray()) {
            const auto fact = raw.toObject();
            const auto hash = hashOf(fact);
            if (hash.isEmpty())
                continue;
            const auto time = positive(fact.value("collected_at_ms"));
            const auto mix = positive(fact.value("mixsong_id"));
            if (!collectIndex.contains(hash)) {
                collectIndex.insert(hash, collects.size());
                Item item;
                item.hash = hash;
                item.count = 0;
                collects.append(item);
            }
            auto &item = collects[collectIndex.value(hash)];
            const auto membership = hash + '/' + list.value("key").toString();
            if (!memberships.contains(membership)) {
                ++item.count;
                memberships.insert(membership);
            }
            item.time = qMax(item.time, time > 0 ? time : now);
            if (!item.mix)
                item.mix = mix;
            if (list.value("liked").toBool())
                item.flags = 32;
        }
    }
    for (const auto &value : history) {
        const auto row = value.toObject();
        const auto hash = hashOf(row);
        if (hash.isEmpty())
            continue;
        const auto time = positive(row.value("played_at"));
        const auto duration = positive(row.value("duration_ms"));
        const auto count = qMax<qint64>(1, positive(row.value("play_count")));
        const auto threshold = duration > 0 ? qMin<qint64>(120000, duration) : 120000;
        const bool complete = positive(row.value("listened_ms")) / count >= threshold;
        const auto timestamp = time > 0 ? time : now;
        const auto key =
            hash + "/" + QString::number(complete) + "/" +
            QString::number(qMax<qint64>(0, (timestamp - WeekBase + WeekMs - 1) / WeekMs));
        if (playIndex.contains(key)) {
            auto &item = plays[playIndex.value(key)];
            ++item.count;
            if (!item.mix)
                item.mix = positive(row.value("mixsong_id"));
            item.time = qMax(item.time, timestamp);
            continue;
        }
        playIndex.insert(key, plays.size());
        Item item;
        item.hash = hash;
        item.time = timestamp;
        item.mix = positive(row.value("mixsong_id"));
        item.category = complete ? 3 : 4;
        item.flags = complete ? 1 : 0;
        item.source = quint32(positive(row.value("source")));
        plays.append(item);
    }
    for (const auto &value : garbage) {
        const auto row = value.toObject();
        const auto hash = hashOf(row);
        if (hash.isEmpty())
            continue;
        const auto time = positive(row.value("removed_at_ms"));
        if (garbageIndex.contains(hash)) {
            auto &item = dislikes[garbageIndex.value(hash)];
            item.time = qMax(item.time, time > 0 ? time : now);
            if (!item.mix)
                item.mix = positive(row.value("mixsong_id"));
            continue;
        }
        garbageIndex.insert(hash, dislikes.size());
        Item item;
        item.hash = hash;
        item.time = time > 0 ? time : now;
        item.mix = positive(row.value("mixsong_id"));
        item.category = 5;
        dislikes.append(item);
    }
    QJsonArray out;
    append(out, collects, CollectLimit);
    append(out, plays, HistoryLimit);
    append(out, dislikes, GarbageLimit);
    return out;
}
} // namespace EchoMusic::PersonalFmClientPlaylist
