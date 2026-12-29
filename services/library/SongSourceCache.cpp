#include "SongSourceCache.h"
#include "SongPresentation.h"
#include <QJsonArray>
#include <QTimer>
#include <utility>
namespace EchoMusic
{
SongSourceCache::SongSourceCache(SessionDatabase &database, QObject *parent)
    : QObject(parent), m_database(database), m_store(database)
{
}
void SongSourceCache::cache(QJsonArray songs, QObject *consumer, Completion done,
                            SongDatasetStore::Loader loader, QList<QJsonObject> presentations,
                            FirstWindow firstWindow)
{
    if (!consumer)
        return;
    if (!presentations.isEmpty() && presentations.size() != songs.size()) {
        done({}, tr("歌曲展示缓存数量不匹配"));
        return;
    }
    struct Page
    {
        QJsonArray songs;
        QList<QJsonObject> presentations;
        QList<SongDatasetStore::CachedRow> rows;
        SongDatasetStore::Generation generation;
        qsizetype cursor = 0;
        bool waiting = false;
        Completion done;
        FirstWindow firstWindow;
    };
    auto page = std::make_shared<Page>();
    page->songs = std::move(songs);
    page->generation = m_store.create(std::move(loader));
    page->presentations = std::move(presentations);
    page->done = std::move(done);
    page->firstWindow = std::move(firstWindow);
    auto *request = new QObject(this);
    connect(consumer, &QObject::destroyed, request, &QObject::deleteLater);
    connect(&m_database, &SessionDatabase::aboutToInvalidate, request, &QObject::deleteLater);
    const QPointer<QObject> lifetime(request), guard(consumer);
    auto step = std::make_shared<std::function<void()>>();
    std::weak_ptr<std::function<void()>> weak = step;
    *step = [this, page, lifetime, guard, weak] {
        if (!lifetime)
            return;
        if (!guard) {
            lifetime->deleteLater();
            return;
        }
        if (page->waiting)
            return;
        if (page->cursor == page->songs.size()) {
            page->waiting = true;
            lifetime->deleteLater();
            // Publication can synchronously build several indexes. The committed
            // rows now own their records, so retire the input before building them.
            page->songs = {};
            page->presentations = {};
            page->done(std::move(page->rows), {});
            return;
        }
        QList<SongDatasetStore::Row> rows;
        const auto first = page->cursor;
        for (auto i = first; i < page->songs.size() && i < first + 128; ++i) {
            SongDatasetStore::Row row;
            row.song = page->songs[i].toObject();
            row.ordinal = i;
            if (!page->presentations.isEmpty())
                row.presentation = page->presentations[i];
            rows.append(std::move(row));
        }
        auto identities = std::make_shared<QList<SongDatasetStore::Identity>>();
        const bool suppliedPresentation = !page->presentations.isEmpty();
        page->waiting = true;
        if (!m_store.append(
                page->generation, std::move(rows), lifetime,
                [page, lifetime, guard, identities, step = weak.lock()](auto result) {
                    if (!lifetime)
                        return;
                    if (!guard) {
                        lifetime->deleteLater();
                        return;
                    }
                    if (!result.error.isEmpty()) {
                        lifetime->deleteLater();
                        page->done({}, result.error);
                        return;
                    }
                    for (int i = 0; i < result.rows.size(); ++i) {
                        const auto &row = result.rows[i];
                        ++page->cursor;
                        page->rows.append({result.generation, row, (*identities)[i]});
                    }
                    page->waiting = false;
                    if (page->firstWindow && page->cursor < page->songs.size()) {
                        auto ready = std::exchange(page->firstWindow, {});
                        ready(page->rows);
                    }
                    if (lifetime && guard)
                        (*step)();
                },
                [identities, suppliedPresentation](auto &rows) {
                    identities->reserve(rows.size());
                    for (auto &row : rows) {
                        auto presentation = std::move(row.presentation);
                        row = SongPresentation::row(row.song, row.ordinal);
                        if (suppliedPresentation)
                            row.presentation = std::move(presentation);
                        row.extra = row.presentation.value("extra").toString();
                        auto identity = SongPresentation::reference(row.song, {}, {}).identity;
                        if (suppliedPresentation) {
                            identity.playable = row.presentation.value("playable").toBool();
                            identity.trackPlayable =
                                row.presentation.value("track_playable").toBool();
                        }
                        identities->append(std::move(identity));
                    }
                }))
            page->waiting = false;
    };
    connect(&m_database, &SessionDatabase::capacityAvailable, request, [step] { (*step)(); });
    QTimer::singleShot(0, request, [step] { (*step)(); });
}
} // namespace EchoMusic
