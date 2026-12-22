#include "FavoriteClassifications.h"
#include <QJsonArray>
#include <QDateTime>
#include <QMap>
#include <algorithm>

namespace EchoMusic
{
namespace
{
using Ids = QList<qint64>;
using Artist = QPair<QString, QString>;
struct Groups
{
    QHash<int, Ids> matches;
    QMap<int, Ids> anniversaries;
    QMap<Artist, Ids> artists;
};
} // namespace

FavoriteClassifications::Tags FavoriteClassifications::match(const QJsonObject &facts)
{
    Tags tags;
    const auto published = facts.value("published").toInt();
    if (published != 1 && published != 3)
        return tags;
    tags.published = true;
    for (const auto &v : facts.value("artists").toArray()) {
        const auto artist = v.toObject();
        const auto name = artist.value("name").toString();
        if (!name.isEmpty())
            tags.artists.append({artist.value("id").toString(), name});
    }
    const auto year = facts.value("year").toInt();
    if (year > 0 && year < 2000)
        tags.types.append(17);
    const auto genre = facts.value("genre").toString().toULongLong();
    const auto attr = facts.value("attributes").toString().toULongLong();
    const auto bpm = facts.value("bpm").toInt();
    if (!(genre & (1ULL << 1)) && bpm >= 120)
        tags.types.append(19);
    if (!(genre & (1ULL << 22)) && bpm > 0 && bpm < 85)
        tags.types.append(20);
    static const QStringList languages{"国语", "粤语", "韩语", "日语", "英语"};
    const int language = languages.indexOf(facts.value("language").toString());
    if (language >= 0)
        tags.types.append(21 + language);
    static constexpr std::pair<int, int> bits[] = {{26, 22}, {28, 1},  {29, 6},
                                                   {30, 2},  {31, 10}, {32, 16}};
    for (auto [type, bit] : bits)
        if (genre & (1ULL << bit))
            tags.types.append(type);
    if (attr & (1ULL << 9))
        tags.types.append(27);
    if (attr & (1ULL << 27))
        tags.types.append(33);
    return tags;
}

FavoriteClassifications::Result FavoriteClassifications::classify(const QJsonArray &source,
                                                                  const QJsonObject &definition,
                                                                  const QHash<qint64, Fact> &facts,
                                                                  const QString &selectedKey)
{
    Result result;
    result.selectedKey = selectedKey;
    Groups groups;
    const auto now = QDateTime::currentSecsSinceEpoch();
    QSet<qint64> seen;
    for (qsizetype i = 0; i < source.size(); ++i) {
        const auto row = source.at(i).toObject();
        const auto id = row.value("song").toObject().value("id").toString().toLongLong();
        if (id <= 0 || seen.contains(id))
            continue;
        seen.insert(id);
        const auto fact = facts.constFind(id);
        if (fact == facts.cend())
            continue;
        const auto *tags = std::get_if<Tags>(&fact.value());
        if (!tags)
            tags = &result.matched.insert(id, match(std::get<QJsonObject>(*fact))).value();
        if (!tags->published)
            continue;
        const auto collected = row.value("collected_at_seconds").toInteger();
        if (collected > 0 && collected < now) {
            const int years = int((now - collected) / (365.25 * 86400));
            if (years > 0)
                groups.anniversaries[years].append(id);
        }
        for (const auto &key : tags->artists) {
            auto &ids = groups.artists[key];
            if (ids.isEmpty() || ids.last() != id)
                ids.append(id);
        }
        for (const int type : tags->types)
            groups.matches[type].append(id);
    }
    const auto definitions = definition.value("cards").toArray();
    QSet<QString> serverArtists;
    for (const auto &value : definitions) {
        const auto c = value.toObject();
        if (c.value("type").toInt() == 14)
            serverArtists.insert(c.value("artist_id").toString());
    }
    QHash<int, QList<Card>> byType;
    for (const auto &value : definitions) {
        const auto c = value.toObject();
        const auto type = c.value("type").toInt();
        const auto name = c.value("name").toString();
        const auto minimum = c.value("minimum").toInt();
        auto local = [&](const QString &suffix, const QString &label, const Ids &ids,
                         bool visible = true) {
            const auto key = QString::number(type) + ":" + suffix;
            // Display thresholds must not change the scope of an active filter.
            if (key == selectedKey)
                result.selectedIds = ids;
            if (!visible || ids.isEmpty() || ids.size() < minimum)
                return;
            byType[type].append(Card{key, label, type, 0, ids.size(), ids.first(), ids, -1, true});
        };
        if (type == 13) {
            for (auto it = groups.anniversaries.cend(); it != groups.anniversaries.cbegin();) {
                --it;
                const auto n = QString::number(it.key());
                local(n, QString(name).replace("{n}", n), it.value(), byType[type].size() < 4);
            }
        } else if (type == 15) {
            for (auto it = groups.artists.cbegin(); it != groups.artists.cend(); ++it) {
                const auto &artist = it.key();
                local(artist.first + ":" + artist.second, artist.second, it.value(),
                      !serverArtists.contains(artist.first));
            }
            auto &cards = byType[type];
            std::stable_sort(cards.begin(), cards.end(),
                             [](const auto &a, const auto &b) { return a.count > b.count; });
        } else if (type == 16) {
            // Reserved local definition with no matching rule.
            continue;
        } else if (type == 17 || (type >= 19 && type <= 33)) {
            const bool visible =
                type != 21 ||
                (source.size() > 100 && groups.matches.value(21).size() * 2 <= source.size());
            local({}, name, groups.matches.value(type), visible);
        } else if (c.value("count").toInteger() > 0) {
            const auto key =
                QString::number(type) + ":" + c.value("artist_id").toString() + ":" + name;
            byType[type].append(Card{key,
                                     name,
                                     type,
                                     c.value("version").toInteger(),
                                     c.value("count").toInteger(),
                                     c.value("first_id").toString().toLongLong(),
                                     {}});
        }
    }
    // Flatten two-card rows without creating offscreen controls or exposing the ID lists to QML.
    int groupIndex = 0;
    for (const auto &value : definition.value("groups").toArray()) {
        ++groupIndex;
        const auto group = value.toObject();
        int remaining = group.value("limit").toInt(std::numeric_limits<int>::max());
        QString title = group.value("title").toString();
        QVariantList pair;
        auto flush = [&] {
            if (pair.isEmpty())
                return;
            result.rows.append(
                QVariantMap{{"group", groupIndex}, {"title", title}, {"cards", pair}});
            title.clear();
            pair.clear();
        };
        for (const auto &cid : group.value("types").toArray()) {
            for (const auto &card : byType.value(cid.toInt())) {
                if (remaining <= 0)
                    break;
                --remaining;
                result.cards.insert(card.key, card)->row = result.rows.size();
                pair.append(QVariantMap{{"key", card.key},
                                        {"name", card.name},
                                        {"count", card.count},
                                        {"first", card.first}});
                if (pair.size() == 2)
                    flush();
            }
        }
        flush();
    }
    if (result.cards.size() < definition.value("minimum").toInt() ||
        !definition.value("visible").toBool(true)) {
        result.rows.clear();
        result.cards.clear();
    }
    return result;
}
} // namespace EchoMusic
