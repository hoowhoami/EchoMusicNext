#include "SongSourceCache.h"
#include <QJsonArray>
#include <QTimer>
#include <utility>
#include <algorithm>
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
            page->done(std::move(page->rows), {});
            return;
        }
        const auto first = page->cursor;
        const auto count = std::min<qsizetype>(128, page->songs.size() - first);
        QJsonArray songs;
        for (qsizetype i = first; i < first + count; ++i)
            songs.append(page->songs[i]);
        const auto presentations = page->presentations.isEmpty()
                                       ? QList<QJsonObject>{}
                                       : page->presentations.mid(first, count);
        page->waiting = true;
        if (!m_store.appendSongs(page->generation, std::move(songs), first, presentations, lifetime,
                                 [page, lifetime, guard, step = weak.lock()](auto result) {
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
                                     page->cursor += result.rows.size();
                                     page->rows.append(std::move(result.rows));
                                     page->waiting = false;
                                     if (page->firstWindow && page->cursor < page->songs.size()) {
                                         auto ready = std::exchange(page->firstWindow, {});
                                         ready(page->rows);
                                     }
                                     if (lifetime && guard)
                                         (*step)();
                                 }))
            page->waiting = false;
    };
    connect(&m_database, &SessionDatabase::capacityAvailable, request, [step] { (*step)(); });
    QTimer::singleShot(0, request, [step] { (*step)(); });
}
} // namespace EchoMusic
