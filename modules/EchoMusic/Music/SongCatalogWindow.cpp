#include "SongCatalogModel.h"
#include "SongMetadataService.h"
#include "SongPresentation.h"
#include <algorithm>
#include <limits>
#include <QUrl>

namespace EchoMusic
{
void SongCatalogModel::setPresentationWindow(QObject *consumer, int first, int last,
                                             bool sourceOrder)
{
    if (!consumer)
        return;
    m_viewportManaged = true;
    if (first < 0 || last < first) {
        clearPresentationWindow(consumer);
        return;
    }
    auto it = m_presentationWindows.find(consumer);
    if (it != m_presentationWindows.end() && it->first == first && it->last == last &&
        it->sourceOrder == sourceOrder)
        return;
    if (it == m_presentationWindows.end()) {
        PresentationWindow window;
        window.destroyed = connect(consumer, &QObject::destroyed, this,
                                   [this, consumer] { clearPresentationWindow(consumer); });
        it = m_presentationWindows.insert(consumer, window);
    }
    it->first = first;
    it->last = last;
    it->sourceOrder = sourceOrder;
    syncPresentationWindows();
}
void SongCatalogModel::clearPresentationWindow(QObject *consumer)
{
    const auto it = m_presentationWindows.find(consumer);
    if (it != m_presentationWindows.end()) {
        disconnect(it->destroyed);
        m_presentationWindows.erase(it);
    }
    syncPresentationWindows();
}
void SongCatalogModel::syncPresentationWindows()
{
    if (!m_viewportManaged)
        return;
    QSet<int> wanted;
    for (const auto &window : m_presentationWindows) {
        const auto size = window.sourceOrder ? int(m_entries.size()) : count();
        const auto last = std::min(window.last, size - 1);
        for (int row = std::max(0, window.first); row <= last; ++row)
            wanted.insert(window.sourceOrder ? row : m_order[row]);
    }
    m_presentedSources = std::move(wanted);
}
SongCatalogModel::ViewPtr SongCatalogModel::viewFor(int source) const
{
    if (m_cacheStale)
        return {};
    const auto &entry = m_entries[source];
    if (entry.view)
        return entry.view;
    if (m_store && entry.record)
        if (const auto cell =
                m_store->display(entry.source ? entry.source : m_generation, entry.record))
            return cell->value;
    return {};
}
SongCatalogModel::Entry SongCatalogModel::storedEntry(const QJsonObject &value, const Entry &base)
{
    auto result = base;
    result.view = SongPresentation::storedDisplay(value);
    return result;
}
void SongCatalogModel::retireViews(const QSet<int> &sources)
{
    if (!m_store || m_cards)
        return;
    for (const auto source : sources)
        bindDisplay(source);
}
void SongCatalogModel::bindDisplay(int source)
{
    auto &entry = m_entries[source];
    if (!entry.record || !m_store)
        return;
    const auto generation = entry.source ? entry.source : m_generation;
    if (const auto cell = m_store->display(generation, entry.record)) {
        entry.display = cell;
        if (!m_dirtyPresentations.contains(source) && !m_displayWriting.contains(source)) {
            entry.view = cell->value;
            entry.incomplete = SongMetadataService::needsCompletion(entry.view->domainSong);
        }
    }
    if (!m_displayRows.contains(entry.record, source))
        m_displayRows.insert(entry.record, source);
    if (m_displayWatches.contains(generation.get()))
        return;
    const auto *owner = generation.get();
    m_displayWatches.insert(
        owner,
        m_store->watchDisplays(generation, this, [this, owner](const QList<qint64> &records) {
            if (m_cacheStale)
                return;
            QSet<int> changed;
            bool orderMayChange = false;
            for (const auto record : records)
                for (const auto source : m_displayRows.values(record)) {
                    auto &entry = m_entries[source];
                    const auto generation = entry.source ? entry.source : m_generation;
                    if (generation.get() != owner || m_dirtyPresentations.contains(source) ||
                        m_displayWriting.contains(source))
                        continue;
                    const auto cell = m_store->display(generation, record);
                    if (!cell || !cell->value)
                        continue;
                    const auto before = entry.view;
                    entry.view = cell->value;
                    entry.incomplete = SongMetadataService::needsCompletion(entry.view->domainSong);
                    if (before && *before == *entry.view)
                        continue;
                    orderMayChange |= !before || before->title != entry.view->title ||
                                      before->artist != entry.view->artist ||
                                      before->album != entry.view->album ||
                                      before->durationMs != entry.view->durationMs;
                    ++entry.presentationRevision;
                    changed.insert(source);
                }
            notifyPresentations(changed, orderMayChange, false);
        }));
}
void SongCatalogModel::loadViews(QList<int> sources, QObject *consumer,
                                 std::function<void(QList<Entry>)> done)
{
    if (!consumer || m_cacheStale)
        return;
    QList<Entry> entries;
    entries.reserve(sources.size());
    for (const auto source : sources)
        entries.append(m_entries[source]);
    if (!m_store) {
        done(std::move(entries));
        return;
    }
    // Preserve the cancellable, bounded continuation contract for metadata and
    // command scans. Reading display fields itself never queues a SQL job.
    const auto epoch = m_storageEpoch;
    QTimer::singleShot(0, consumer,
                       [guard = QPointer<SongCatalogModel>(this), epoch,
                        entries = std::move(entries), done = std::move(done)]() mutable {
                           if (guard && epoch == guard->m_storageEpoch && !guard->m_cacheStale)
                               done(std::move(entries));
                       });
}
void SongCatalogModel::requestPresentations(const QStringList &ids, QObject *consumer,
                                            std::function<void(QJsonArray)> done)
{
    QList<int> sources;
    for (const auto &id : ids)
        if (const auto found = m_indices.constFind(id); found != m_indices.cend())
            sources.append(*found);
    loadViews(std::move(sources), consumer, [done = std::move(done)](auto rows) {
        QJsonArray values;
        for (const auto &row : rows)
            values.append(row.view->domainSong);
        done(std::move(values));
    });
}
void SongCatalogModel::requestCover(QObject *consumer, std::function<void(QString)> done)
{
    struct Scan
    {
        qsizetype cursor = 0;
        std::function<void(QString)> done;
    };
    auto state = std::make_shared<Scan>();
    state->done = std::move(done);
    auto *request = new QObject(this);
    connect(consumer, &QObject::destroyed, request, &QObject::deleteLater);
    if (m_sessionDatabase)
        connect(m_sessionDatabase, &SessionDatabase::aboutToInvalidate, request,
                &QObject::deleteLater);
    const QPointer<QObject> guard(consumer), lifetime(request);
    const auto epoch = m_storageEpoch;
    auto step = std::make_shared<std::function<void()>>();
    std::weak_ptr<std::function<void()>> weak = step;
    *step = [this, state, guard, lifetime, epoch, weak] {
        if (!lifetime)
            return;
        if (!guard || epoch != m_storageEpoch) {
            lifetime->deleteLater();
            return;
        }
        if (state->cursor == m_entries.size()) {
            lifetime->deleteLater();
            state->done({});
            return;
        }
        QList<int> sources;
        for (auto i = state->cursor; i < m_entries.size() && i < state->cursor + 128; ++i)
            sources.append(int(i));
        loadViews(sources, lifetime, [state, guard, lifetime, step = weak.lock()](auto rows) {
            if (!guard || !lifetime)
                return;
            for (const auto &row : rows) {
                const auto &cover = row.view->cover;
                const QUrl url(cover);
                if (url.isValid() && (url.scheme() == "https" || url.scheme() == "http")) {
                    lifetime->deleteLater();
                    state->done(cover);
                    return;
                }
            }
            state->cursor += rows.size();
            (*step)();
        });
    };
    (*step)();
}
void SongCatalogModel::flushMetadata()
{
    if (m_cacheStale || !m_store || m_metadataLoading || m_pendingMetadata.isEmpty() ||
        m_storageFailed || m_presentationWriting || !m_dirtyPresentations.isEmpty())
        return;
    QList<int> sources;
    for (const auto source : m_pendingMetadata) {
        sources.append(source);
        if (sources.size() == 128)
            break;
    }
    const auto epoch = m_storageEpoch;
    m_metadataLoading = true;
    loadViews(sources, this, [this, sources, epoch](auto entries) {
        if (epoch != m_storageEpoch)
            return;
        m_metadataLoading = false;
        QSet<int> changed, loaded;
        bool orderMayChange = false;
        for (int i = 0; i < sources.size(); ++i) {
            const auto source = sources[i];
            m_pendingMetadata.remove(source);
            const auto overlays = m_pendingOverlays.take(source);
            auto &entry = m_entries[source];
            if (!entry.view)
                entry.view = entries[i].view;
            loaded.insert(source);
            auto song =
                m_metadata ? m_metadata->replay(entry.view->domainSong) : entry.view->domainSong;
            for (const auto &overlay : overlays)
                song = SongMetadataService::completeSong(song, overlay.toObject());
            if (song == entry.view->domainSong)
                continue;
            const auto before = entry.view;
            const auto id = entry.id;
            applyEntryPresentation(entry, song);
            entry.id = id;
            orderMayChange |=
                before->title != entry.view->title || before->artist != entry.view->artist ||
                before->album != entry.view->album || before->durationMs != entry.view->durationMs;
            changed.insert(source);
        }
        notifyPresentations(changed, orderMayChange);
        retireViews(loaded);
        flushMetadata();
        flushQuery();
        emit presentationProgress();
    });
}
void SongCatalogModel::notifyViewRows(const QSet<int> &sources)
{
    QList<int> rows;
    for (const auto source : sources)
        if (source < m_viewRows.size() && m_viewRows[source] >= 0)
            rows.append(m_viewRows[source]);
    std::sort(rows.begin(), rows.end());
    // A view-window/readiness change does not change row identity, selection or
    // playability. Avoid re-evaluating those bindings and notify each contiguous
    // range once rather than dispatching a full model update for every song.
    static const QList<int> roles{
        Title,      ArtistText,     AlbumText,          CoverUrl,         DurationText, ExtraText,
        DurationMs, PrivilegeTags,  QualityLabel,       QualityTags,      Original,     ArtistLinks,
        AlbumId,    Recommendation, SearchPresentation, PresentationReady};
    for (qsizetype i = 0; i < rows.size();) {
        const int first = rows[i];
        int last = first;
        while (++i < rows.size() && rows[i] == last + 1)
            last = rows[i];
        emit dataChanged(index(first), index(last), roles);
    }
    if (!sources.isEmpty())
        emit changed();
}
} // namespace EchoMusic
