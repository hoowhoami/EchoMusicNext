#include "LyricExtensions.h"
#include <QJsonDocument>
#include <QPointer>
#include <QTimer>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <utility>
#include <memory>
namespace EchoMusic
{
namespace
{
QVariantMap trackContext(const PlaybackTrack &track, bool force, bool preserveCurrent)
{
    return {{"track",
             QVariantMap{
                 {"id", track.id},
                 {"hash", track.hash},
                 {"songId", QString::number(track.songId)},
                 {"albumId", QString::number(track.albumId)},
                 {"title", track.title},
                 {"artist", track.artist},
                 {"album", track.album},
                 {"durationMs", double(track.durationMs)},
                 {"sourceId", track.catalogMetadata.value("plugin_source").toString()},
                 {"data", track.catalogMetadata.value("plugin_data").toObject().toVariantMap()}}},
            {"hash", track.hash},
            {"durationMs", double(track.durationMs)},
            {"force", force},
            {"preserveCurrent", preserveCurrent}};
}
void invoke(QObject *owner, const QVariantMap &context, const LyricExtensions::Resolver &entry,
            const QString &method, LyricExtensions::Reply callback)
{
    auto *attempt = new QObject(owner);
    auto *timer = new QTimer(attempt);
    timer->setSingleShot(true);
    const QPointer<QObject> guard(owner);
    const QPointer<QObject> lifetime(attempt);
    auto settled = std::make_shared<bool>(false);
    const auto complete = [guard, lifetime, settled,
                           callback = std::move(callback)](bool ok, const QVariant &value) {
        if (!guard || !lifetime || std::exchange(*settled, true))
            return;
        lifetime->deleteLater();
        callback(ok, value);
    };
    QObject::connect(timer, &QTimer::timeout, attempt, [entry, complete] {
        if (entry.valid())
            entry.report("Lyric resolver callback timed out");
        complete(false, {});
    });
    timer->start(2500);
    entry.invoke(method, context, attempt, complete);
}

using Offers = QList<LyricExtensions::Offer>;
void listOffers(QObject *owner, const QVariantMap &context, const LyricExtensions::Resolver &entry,
                std::function<void(Offers)> done)
{
    invoke(
        owner, context, entry, "list",
        [entry, guard = QPointer(owner), done = std::move(done)](bool ok, const QVariant &value) {
            Offers rows;
            if (ok && entry.valid() && value.isValid() && !value.isNull()) {
                const auto list = value.toList();
                bool invalid = value.metaType().id() != QMetaType::QVariantList || list.size() > 64;
                static const QRegularExpression token(R"(\A[A-Za-z0-9_.-]{1,128}\z)");
                QSet<QString> seen;
                for (const auto &item : list) {
                    if (invalid)
                        break;
                    const auto row = item.toMap();
                    const auto id = row.value("id").toString(),
                               title = row.value("title").toString().trimmed();
                    if (row.value("id").metaType().id() != QMetaType::QString ||
                        !token.match(id).hasMatch() ||
                        row.value("title").metaType().id() != QMetaType::QString ||
                        title.isEmpty() || title.size() > 256 ||
                        (row.contains("wordTimed") &&
                         row.value("wordTimed").metaType().id() != QMetaType::Bool) ||
                        (row.contains("scrollable") &&
                         row.value("scrollable").metaType().id() != QMetaType::Bool) ||
                        row.contains("content") || seen.contains(id)) {
                        invalid = true;
                        break;
                    }
                    seen.insert(id);
                    rows.append({entry.key + '/' + id, entry.revision, entry.source, title,
                                 row.value("wordTimed").toBool(),
                                 row.value("scrollable", true).toBool()});
                }
                if (invalid) {
                    rows.clear();
                    entry.report("Expected up to 64 lyric candidates with unique IDs and titles");
                }
            }
            if (guard)
                done(std::move(rows));
        });
}
class ResolveJob final : public QObject
{
public:
    ResolveJob(LyricExtensions &registry, QList<LyricExtensions::Resolver> entries,
               QVariantMap context, QString only, QObject *owner,
               std::function<void(LyricExtensions::Result)> done, bool preview = false)
        : QObject(owner), registry(registry), entries(std::move(entries)),
          context(std::move(context)), only(std::move(only)), done(std::move(done)), direct(preview)
    {
        QTimer::singleShot(0, this, [this] { next(); });
    }

private:
    void finish(LyricExtensions::Result result)
    {
        auto callback = std::exchange(done, {});
        deleteLater();
        if (callback)
            callback(std::move(result));
    }
    void next()
    {
        while (index < entries.size()) {
            const auto entry = entries[index++];
            if (!entry.valid() ||
                (only.isEmpty() ? !entry.automatic : only.section('/', 0, 2) != entry.key))
                continue;
            if (!entry.source.isEmpty()) {
                if (direct) {
                    run(entry, only);
                    return;
                }
                listOffers(this, context, entry, [this, entry](Offers rows) {
                    if (entry.valid())
                        for (const auto &row : rows)
                            if (only.isEmpty() || row.key == only) {
                                run(entry, row.key, row.title);
                                return;
                            }
                    next();
                });
                return;
            }
            if (entry.match)
                invoke(this, context, entry, "match",
                       [this, entry](bool ok, const QVariant &value) {
                           if (!ok || !entry.valid()) {
                               next();
                               return;
                           }
                           if (value.metaType().id() != QMetaType::Bool) {
                               const QPointer<ResolveJob> guard(this);
                               entry.report("Lyric match must return a boolean");
                               if (guard)
                                   next();
                           } else if (value.toBool())
                               run(entry);
                           else
                               next();
                       });
            else
                run(entry);
            return;
        }
        finish({});
    }
    void run(const LyricExtensions::Resolver &entry, const QString &key = {},
             const QString &title = {})
    {
        auto arguments = context;
        if (!key.isEmpty())
            arguments.insert("candidateId", key.section('/', -1));
        invoke(
            this, arguments, entry, key.isEmpty() ? "resolve" : "load",
            [this, entry, key, title](bool ok, const QVariant &value) {
                if (!ok || !entry.valid() || !value.isValid() || value.isNull() ||
                    (value.metaType().id() == QMetaType::Bool && !value.toBool())) {
                    next();
                    return;
                }
                if (value.metaType().id() != QMetaType::QVariantMap) {
                    const QPointer<ResolveJob> guard(this);
                    entry.report("Lyric resolver must return an explicit format/content document");
                    if (guard)
                        next();
                    return;
                }
                const auto document = value.toMap();
                registry.parse(
                    document, this,
                    [this, entry, document, key, title](QJsonObject lyrics, QString error) {
                        if (!entry.valid()) {
                            next();
                            return;
                        }
                        if (!error.isEmpty()) {
                            const QPointer<ResolveJob> guard(this);
                            entry.report(error);
                            if (guard)
                                next();
                        } else
                            finish({key.isEmpty() ? entry.key : key, entry.revision,
                                    key.isEmpty() ? document.value("source", entry.key).toString()
                                                  : entry.source,
                                    lyrics, title});
                    });
            });
    }
    LyricExtensions &registry;
    QList<LyricExtensions::Resolver> entries;
    QVariantMap context;
    QString only;
    std::function<void(LyricExtensions::Result)> done;
    bool direct;
    qsizetype index = 0;
};
} // namespace
LyricExtensions::LyricExtensions(QObject *parent) : QObject(parent), m_parser(this) {}
bool LyricExtensions::add(Resolver resolver)
{
    if (m_resolvers.size() >= 128)
        return false;
    m_resolvers.append(resolver);
    std::sort(m_resolvers.begin(), m_resolvers.end(), [](const auto &a, const auto &b) {
        return a.order != b.order ? a.order < b.order : a.key < b.key;
    });
    if (resolver.source.isEmpty())
        emit changed();
    else
        emit providersChanged(resolver.key, resolver.automatic);
    return true;
}
void LyricExtensions::remove(const QString &key, const QString &revision)
{
    for (int i = 0; i < m_resolvers.size(); ++i) {
        if (m_resolvers[i].key != key || m_resolvers[i].revision != revision)
            continue;
        const auto entry = m_resolvers.takeAt(i);
        if (entry.source.isEmpty())
            emit changed();
        else
            emit providersChanged(key, entry.automatic);
        return;
    }
}
bool LyricExtensions::contains(const QString &key, const QString &revision) const
{
    return std::any_of(m_resolvers.begin(), m_resolvers.end(), [&](const auto &e) {
        return e.key == key.section('/', 0, 2) && (revision.isEmpty() || e.revision == revision) &&
               e.valid();
    });
}
bool LyricExtensions::hasResolvers() const
{
    return std::any_of(m_resolvers.cbegin(), m_resolvers.cend(),
                       [](const auto &r) { return r.automatic; });
}
bool LyricExtensions::hasProviders() const
{
    return std::any_of(m_resolvers.cbegin(), m_resolvers.cend(),
                       [](const auto &r) { return !r.source.isEmpty(); });
}
QObject *LyricExtensions::list(const PlaybackTrack &track, bool force, QObject *owner,
                               std::function<void(Offers)> done)
{
    auto *job = new QObject(owner);
    // List concurrently, publish in registry order regardless of completion order.
    QTimer::singleShot(
        0, job, [this, job, context = trackContext(track, force, true), done = std::move(done)] {
            QList<Resolver> providers;
            for (const auto &entry : std::as_const(m_resolvers))
                if (!entry.source.isEmpty() && entry.valid())
                    providers.append(entry);
            if (providers.isEmpty()) {
                job->deleteLater();
                done({});
                return;
            }
            struct Batch
            {
                QMap<int, Offers> parts;
                int pending = 0;
            };
            auto batch = std::make_shared<Batch>();
            batch->pending = providers.size();
            const QPointer<QObject> guard(job);
            for (int i = 0; i < providers.size() && guard; ++i) {
                listOffers(job, context, providers.at(i), [job, i, batch, done](Offers rows) {
                    batch->parts.insert(i, std::move(rows));
                    if (--batch->pending)
                        return;
                    Offers merged;
                    for (const auto &part : std::as_const(batch->parts)) {
                        merged.append(part);
                        if (merged.size() >= 256)
                            break;
                    }
                    job->deleteLater();
                    done(merged.first(qMin(qsizetype(256), merged.size())));
                });
            }
        });
    return job;
}
QObject *LyricExtensions::load(const PlaybackTrack &track, const QString &key, QObject *owner,
                               std::function<void(Result)> done)
{
    return new ResolveJob(*this, m_resolvers, trackContext(track, false, true), key, owner,
                          std::move(done), true);
}
QObject *LyricExtensions::resolve(const PlaybackTrack &track, bool force, bool preserveCurrent,
                                  const QString &only, QObject *owner,
                                  std::function<void(Result)> done)
{
    // An empty registry has no asynchronous work or resources to own. Preserve
    // the normal host lookup path without manufacturing a resolver job.
    if (m_resolvers.isEmpty()) {
        done({});
        return nullptr;
    }
    auto context = trackContext(track, force, preserveCurrent);
    return new ResolveJob(*this, m_resolvers, context, only, owner, std::move(done));
}
QString LyricExtensions::validate(const QVariantMap &document)
{
    const QStringList keys{"format", "content",     "encoding",
                           "source", "translation", "romanization"};
    for (auto it = document.begin(); it != document.end(); ++it)
        if (!keys.contains(it.key()) || it.value().metaType().id() != QMetaType::QString ||
            it.value().toString().toUtf8().size() > (it.key() == "source" ? 1024 : 1024 * 1024))
            return "Invalid or oversized lyric document field";
    if (!document.contains("content") ||
        !QStringList{"lrc", "krc", "yrc", "ttml"}.contains(document.value("format").toString()) ||
        !QStringList{"text", "base64"}.contains(document.value("encoding", "text").toString()) ||
        (document.value("encoding").toString() == "base64" &&
         document.value("format").toString() != "krc"))
        return "Explicit lyric format/content or encoding is invalid";
    if (QJsonDocument::fromVariant(document).toJson(QJsonDocument::Compact).size() >
        4 * 1024 * 1024)
        return "Lyric document exceeds the worker request budget";
    return {};
}
QObject *LyricExtensions::parse(const QVariantMap &document, QObject *owner, Parsed done)
{
    return m_parser.submit(LyricParser::Source::Document, document, owner,
                           [done = std::move(done)](LyricParser::Result result) {
                               done(std::move(result.lyrics), std::move(result.error));
                           });
}
QObject *LyricExtensions::parseDownloaded(const QVariantMap &document, QObject *owner, Parsed done)
{
    return m_parser.submit(LyricParser::Source::Downloaded, document, owner,
                           [done = std::move(done)](LyricParser::Result result) {
                               done(std::move(result.lyrics), std::move(result.error));
                           });
}
QObject *LyricExtensions::parseEmbedded(const QString &text, QObject *owner, Parsed done)
{
    return m_parser.submit(LyricParser::Source::Embedded, {{"content", text}}, owner,
                           [done = std::move(done)](LyricParser::Result result) {
                               done(std::move(result.lyrics), std::move(result.error));
                           });
}
} // namespace EchoMusic
