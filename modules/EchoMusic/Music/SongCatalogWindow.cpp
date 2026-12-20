#include "SongCatalogModel.h"
#include "SongMetadataService.h"
#include "SongPresentation.h"
#include <algorithm>
#include <limits>
#include <QUrl>

namespace EchoMusic
{
namespace
{
constexpr auto cacheLifetime = std::numeric_limits<qint64>::max();
constexpr quint64 viewBudget = 4 * 1024 * 1024;
} // namespace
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
bool SongCatalogModel::presentationWanted(int source) const
{
    return !m_viewportManaged || m_presentedSources.contains(source);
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
    auto changed = m_presentedSources;
    changed.unite(wanted);
    for (const auto source : m_presentedSources)
        if (wanted.contains(source))
            changed.remove(source);
    m_presentedSources = std::move(wanted);
    for (const auto source : m_hotViews.keys())
        if (!m_presentedSources.contains(source))
            m_hotViews.remove(source);
    m_viewDemand.clear();
    for (const auto source : m_presentedSources)
        if (source < m_entries.size() && !m_entries[source].view && !m_hotViews.peek(source))
            m_viewDemand.insert(source, true, cacheLifetime);
    if (!m_viewDemand.size())
        m_viewLoad.stop();
    else
        m_viewLoad.start();
    notifyViewRows(changed);
}
SongCatalogModel::ViewPtr SongCatalogModel::viewFor(int source) const
{
    if (m_cacheStale || !presentationWanted(source))
        return {};
    const auto &entry = m_entries[source];
    if (entry.view) {
        m_viewDemand.insert(source, true, cacheLifetime);
        return entry.view;
    }
    if (auto cached = m_hotViews.lookup(source))
        return *cached;
    auto *model = const_cast<SongCatalogModel *>(this);
    // Demand is bounded and coalesced. A fast jump retires old, unadmitted
    // windows rather than queuing a read for every row passed along the way.
    const int visible = source < m_viewRows.size() ? m_viewRows[source] : -1;
    if (m_viewportManaged)
        m_viewDemand.insert(source, true, cacheLifetime);
    else if (visible >= 0)
        for (int row = std::max(0, visible - 24); row < std::min(count(), visible + 49); ++row)
            m_viewDemand.insert(m_order[row], true, cacheLifetime);
    else
        m_viewDemand.insert(source, true, cacheLifetime);
    model->m_viewLoad.start();
    return {};
}
SongCatalogModel::Entry SongCatalogModel::storedEntry(const QJsonObject &value, const Entry &base)
{
    auto result = base;
    result.view = songEntry(value.value("song").toObject()).view;
    result.view->badges = value.value("badges").toArray().toVariantList();
    result.view->quality = value.value("quality").toString();
    result.view->qualityTags = value.value("quality_tags").toArray().toVariantList();
    result.view->original = value.value("original").toBool();
    result.view->extra = value.value("extra").toString();
    return result;
}
void SongCatalogModel::retireViews(const QSet<int> &sources)
{
    if (!m_store || m_cards)
        return;
    for (const auto source : sources) {
        auto &entry = m_entries[source];
        if (!entry.record || !entry.view || m_dirtyPresentations.contains(source))
            continue;
        // Explicit windows remain owners after a ready row leaves the read
        // queue. Source/metadata commits must not drop its visible projection.
        if (presentationWanted(source) &&
            (m_viewportManaged || m_viewDemand.lookup(source) || m_hotViews.lookup(source))) {
            auto view = entry.view;
            view.detach();
            // Public plugin data is read for the menu/action, never retained
            // as part of a scrolling row's presentation window.
            view->domainSong = SongPresentation::projection(view->domainSong);
            const auto cost = SongDatasetStore::estimateCost(view->domainSong) + 1024;
            // One oversized presentation can still make progress. It occupies
            // the entire declared window budget instead of causing read loops.
            m_hotViews.insert(source, std::move(view), cacheLifetime, std::min(cost, viewBudget));
        }
        m_viewDemand.remove(source);
        entry.view.reset();
    }
}
void SongCatalogModel::loadViews(QList<int> sources, QObject *consumer,
                                 std::function<void(QList<Entry>)> done)
{
    struct Read
    {
        QList<Entry> rows;
        qsizetype cursor = 0;
        bool waiting = false;
        std::function<void(QList<Entry>)> done;
    };
    auto state = std::make_shared<Read>();
    for (const auto source : sources) {
        auto entry = m_entries[source];
        if (!entry.view)
            if (auto cached = m_hotViews.lookup(source))
                entry.view = *cached;
        state->rows.append(std::move(entry));
    }
    state->done = std::move(done);
    if (!m_store) {
        state->done(std::move(state->rows));
        return;
    }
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
        if (state->waiting)
            return;
        while (state->cursor < state->rows.size() && state->rows[state->cursor].view)
            ++state->cursor;
        if (state->cursor == state->rows.size()) {
            state->waiting = true;
            lifetime->deleteLater();
            state->done(std::move(state->rows));
            return;
        }
        const auto first = state->cursor;
        SongDatasetStore::Snapshot snapshot{m_generation, {}};
        for (auto i = first; i < state->rows.size() && i < first + 128; ++i) {
            const auto &entry = state->rows[i];
            if (entry.view)
                break;
            snapshot.rows.append({entry.record, i, entry.id, entry.source});
        }
        state->waiting = true;
        if (!m_store->readPresentations(
                std::move(snapshot), 0, lifetime,
                [this, state, first, guard, lifetime, epoch, step = weak.lock()](auto result) {
                    if (!lifetime)
                        return;
                    if (!guard || epoch != m_storageEpoch) {
                        lifetime->deleteLater();
                        return;
                    }
                    if (!result.error.isEmpty()) {
                        lifetime->deleteLater();
                        failStorage(result.error);
                        return;
                    }
                    for (qsizetype i = 0; i < result.values.size(); ++i)
                        state->rows[first + i] =
                            storedEntry(result.values[i], state->rows[first + i]);
                    state->cursor += result.next;
                    state->waiting = false;
                    (*step)();
                }))
            state->waiting = false;
    };
    connect(m_sessionDatabase, &SessionDatabase::capacityAvailable, request, [step] { (*step)(); });
    QTimer::singleShot(0, request, [step] { (*step)(); });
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
void SongCatalogModel::flushViewReads()
{
    if (m_cacheStale || !m_store || m_loadingViews || m_storageFailed)
        return;
    QList<int> sources;
    for (const auto source : m_viewDemand.keys()) {
        if (m_entries[source].view || m_hotViews.lookup(source))
            m_viewDemand.remove(source);
        else {
            sources.append(source);
            if (sources.size() == 128)
                break;
        }
    }
    if (sources.isEmpty())
        return;
    const auto epoch = m_storageEpoch;
    m_loadingViews = true;
    loadViews(sources, this, [this, sources, epoch](auto entries) {
        if (epoch != m_storageEpoch)
            return;
        m_loadingViews = false;
        QSet<int> ready;
        for (int i = 0; i < sources.size(); ++i) {
            const auto source = sources[i];
            if (!m_viewDemand.lookup(source))
                continue;
            if (!m_entries[source].view)
                m_entries[source].view = entries[i].view;
            ready.insert(source);
        }
        retireViews(ready);
        notifyViewRows(ready);
        flushViewReads();
    });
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
        // A metadata read can satisfy a pending cold view without changing
        // the song. Retiring it consumes that demand, so publish readiness here
        // rather than relying on a later view-read callback to find it again.
        QSet<int> displayReady;
        for (const auto source : loaded)
            if (!changed.contains(source) && m_viewDemand.lookup(source))
                displayReady.insert(source);
        retireViews(loaded);
        notifyViewRows(displayReady);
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
        Title,          ArtistText,       AlbumText,     CoverUrl,       DurationText,
        ExtraText,      DurationMs,       PrivilegeTags, QualityLabel,   QualityTags,
        Original,       ArtistLinks,      AlbumId,       Recommendation, SearchPresentation,
        ArtistListened, PresentationReady};
    for (qsizetype i = 0; i < rows.size();) {
        const int first = rows[i];
        int last = first;
        while (++i < rows.size() && rows[i] == last + 1)
            last = rows[i];
        emit dataChanged(index(first), index(last), roles);
    }
    // A source-order drawer can display rows outside the filtered model.
    // Notify its live window even if there was no model index for dataChanged.
    for (const auto &window : m_presentationWindows) {
        if (window.sourceOrder && std::any_of(sources.cbegin(), sources.cend(), [&](int source) {
                return source >= window.first && source <= window.last;
            })) {
            emit presentationProgress();
            break;
        }
    }
    // Count/query/sort did not change. Publishing their aggregate signal here
    // also makes recommendation borrowers copy their entire source on scroll.
}
} // namespace EchoMusic
