#include "FavoriteClassifications.h"
#include "ApiClient.h"
#include "CacheCost.h"
#include "FavoriteSongIndex.h"
#include <QDateTime>
#include <QDir>
#include <QFutureWatcher>
#include <QJsonDocument>
#include <QtConcurrentRun>
#include <QTimer>

namespace EchoMusic
{
namespace
{
constexpr qint64 FactLifetime = 30LL * 24 * 60 * 60 * 1000;
QString cacheKey(const QString &key, qint64 version)
{
    return key + ":" + QString::number(version);
}
} // namespace

FavoriteClassifications::FavoriteClassifications(ApiClient &api, FavoriteSongIndex &source,
                                                 QObject *parent)
    : QAbstractListModel(parent), m_api(api), m_source(source)
{
    m_worker.setMaxThreadCount(1);
    connect(&api, &ApiClient::succeeded, this, &FavoriteClassifications::accept);
    connect(&api, &ApiClient::failed, this,
            [this](quint64 id, int, const QByteArray &bytes) { fail(id, bytes); });
    connect(&source, &FavoriteSongIndex::snapshotChanged, this, [this] {
        if (!m_started || m_session != m_api.sessionRevision())
            return;
        // Returning to the page can refresh the shared source. Finish any
        // in-flight read, then reconcile once against the latest snapshot.
        if (m_request || m_working) {
            m_snapshotChanged = true;
            return;
        }
        begin();
    });
    connect(&source, &FavoriteSongIndex::changed, this, [this] {
        if (m_waiting && !m_source.loading())
            begin();
    });
}

void FavoriteClassifications::cancelDialogWork()
{
    delete m_coverConsumer.data();
    m_reading = 0;
    m_coverQueue.clear();
    const auto covers = std::exchange(m_coverRequests, {});
    for (auto id : covers.keys())
        m_api.cancel(id);
    if (const auto ticket = std::exchange(m_cardRequest, 0))
        m_api.cancel(ticket);
    m_cardKey.clear();
    m_cardError.clear();
    m_covers.removeIf([](const auto &entry) { return entry.value().isEmpty(); });
}

void FavoriteClassifications::cancel()
{
    delete m_consumer.data();
    if (const auto ticket = std::exchange(m_request, 0))
        m_api.cancel(ticket);
    m_waiting = false;
    m_working = false;
    m_snapshotChanged = false;
    m_missing.clear();
    m_batch.clear();
    m_facts.clear();
    m_error.clear();
}

void FavoriteClassifications::start()
{
    if (m_started)
        return;
    m_started = true;
    begin();
}

void FavoriteClassifications::clearSelection()
{
    close();
    m_selectedRow = -1;
    m_selected = {};
    emit selectionChanged();
}

void FavoriteClassifications::close()
{
    if (!m_open)
        return;
    m_open = false;
    cancelDialogWork();
    emit changed();
}

void FavoriteClassifications::reset()
{
    emit resetRequested();
    m_started = false;
    m_open = false;
    cancelDialogWork();
    cancel();
    m_positions.clear();
    m_definition = {};
    m_sync = QDeadlineTimer();
    m_cache.clear();
    m_server.clear();
    m_attempts.clear();
    m_covers.clear();
    m_cards.clear();
    m_selectedRow = -1;
    m_selected = {};
    updateRows({});
    emit selectionChanged();
    emit changed();
}

void FavoriteClassifications::open()
{
    if (!m_started)
        return;
    m_open = true;
    if (!organizing() && !m_definition.isEmpty() && m_sync.hasExpired())
        begin();
}
void FavoriteClassifications::begin()
{
    cancel();
    m_positions.clear();
    m_session = m_api.sessionRevision();
    m_consumer = new QObject(this);
    // Keep the last usable projection while reconciling this account. A
    // snapshot update must not cancel an independent card or cover request.
    if (!m_source.complete()) {
        m_waiting = m_source.loading();
        if (!m_waiting)
            m_error = m_source.errorMessage().isEmpty() ? tr("收藏歌曲尚未加载完成")
                                                        : m_source.errorMessage();
    } else if (!m_source.rows().isEmpty()) {
        prepare();
        return;
    } else {
        Result empty;
        empty.selectedKey = m_selected.key;
        publish(std::move(empty));
    }
    emit changed();
}

void FavoriteClassifications::enableCache(const QString &directory)
{
    if (!directory.isEmpty())
        m_cachePath = QDir(directory).filePath("favorite-classifications-v1.sqlite");
}

void FavoriteClassifications::save(quint64 scope, QList<FavoriteClassificationCache::Entry> entries)
{
    if (!m_cachePath.isEmpty() && !entries.isEmpty())
        m_worker.start([path = m_cachePath, scope, entries = std::move(entries)] {
            FavoriteClassificationCache::write(path, scope, entries);
        });
}

void FavoriteClassifications::prepare()
{
    const auto &rows = m_source.rows();
    for (qsizetype i = 0; i < rows.size(); ++i) {
        const auto id =
            rows.at(i).toObject().value("song").toObject().value("id").toString().toLongLong();
        if (id <= 0 || m_positions.contains(id))
            continue;
        m_positions.insert(id, i);
        if (auto fact = m_cache.lookup(id))
            m_facts.insert(id, *fact);
        else if (m_attempts.value(id) < 3)
            m_missing.append(id);
    }
    const auto account = m_api.currentAccountUserId();
    if (m_cachePath.isEmpty() || !account || (m_missing.isEmpty() && !m_definition.isEmpty())) {
        loadDefinitions();
        return;
    }
    m_working = true;
    using Entries = QList<FavoriteClassificationCache::Entry>;
    auto *watcher = new QFutureWatcher<Entries>(m_consumer);
    connect(watcher, &QFutureWatcher<Entries>::finished, m_consumer, [this, watcher] {
        watcher->setParent(this);
        watcher->deleteLater();
        if (m_session != m_api.sessionRevision())
            return;
        m_working = false;
        const auto now = QDateTime::currentMSecsSinceEpoch();
        for (const auto &entry : watcher->result()) {
            const auto ttl = entry.expires - now;
            if (ttl <= 0 || ttl > FactLifetime)
                continue;
            if (entry.key == "definitions") {
                if (m_definition.isEmpty()) {
                    m_definition = entry.data;
                    const auto until = m_definition.take("sync_until").toInteger();
                    m_sync = QDeadlineTimer(qBound(0LL, until - now, 86400000LL));
                }
            } else if (entry.key.startsWith("songs:")) {
                QList<qint64> ids;
                for (const auto &v : entry.data.value("ids").toArray())
                    ids.append(v.toInteger());
                const auto cost = 1 + ids.size() * sizeof(qint64);
                m_server.insert(entry.key.mid(6), std::move(ids), ttl, cost);
            } else {
                const auto id = entry.key.toLongLong();
                if (id <= 0 || entry.data.value("id").toString() != entry.key)
                    continue;
                m_cache.insert(id, entry.data, ttl, jsonValueCost(entry.data));
                m_facts.insert(id, entry.data);
            }
        }
        m_missing.removeIf([this](qint64 id) { return m_facts.contains(id); });
        loadDefinitions();
    });
    watcher->setFuture(QtConcurrent::run(&m_worker, FavoriteClassificationCache::read, m_cachePath,
                                         account, m_missing));
    emit changed();
}

void FavoriteClassifications::loadDefinitions()
{
    if (!m_definition.isEmpty() && !m_sync.hasExpired()) {
        showServerCards();
        return;
    }
    m_stage = Stage::Definitions;
    m_request = m_api.favoriteClassifications(m_definition.value("version").toInteger());
    if (!m_request)
        m_error = tr("智能分类加载失败");
    emit changed();
}

void FavoriteClassifications::showServerCards()
{
    // Empty input projects the ranked server definitions only. Opening a card
    // uses a separate ticket so it can finish before, during or after grouping.
    m_working = true;
    if (m_rows.isEmpty())
        publish(classify({}, m_definition, {}, {}));
    m_working = false;
    nextBatch();
}

void FavoriteClassifications::publish(Result result)
{
    m_cards = std::move(result.cards);
    if (!m_cardKey.isEmpty() && !m_cards.contains(m_cardKey)) {
        if (const auto ticket = std::exchange(m_cardRequest, 0))
            m_api.cancel(ticket);
        m_cardKey.clear();
        m_cardError.clear();
    }
    // Selection can change independently while the worker is running.
    const auto current = m_cards.value(m_selected.key);
    const auto previousRow = std::exchange(m_selectedRow, current.row);
    bool changedIds = false;
    if (m_selected.local && (current.local || result.selectedKey == m_selected.key)) {
        const auto &ids = current.local ? current.ids : result.selectedIds;
        if (m_selected.ids != ids) {
            m_selected.ids = ids;
            changedIds = true;
        }
    }
    updateRows(result.rows);
    if (previousRow != m_selectedRow)
        emit selectionChanged();
    if (changedIds)
        emit selectionContentsChanged();
}

void FavoriteClassifications::updateRows(const QVariantList &rows)
{
    // Rows are ordered by definition group. Insert/remove within that group
    // so ListView keeps the visible delegates anchored when earlier groups grow.
    const auto groupAt = [](const QVariantList &list, int row) {
        return row < list.size() ? list.at(row).toMap().value("group").toInt()
                                 : std::numeric_limits<int>::max();
    };
    int i = 0;
    while (i < m_rows.size() || i < rows.size()) {
        const auto oldGroup = groupAt(m_rows, i);
        const auto newGroup = groupAt(rows, i);
        if (oldGroup == newGroup) {
            if (m_rows.at(i) != rows.at(i)) {
                m_rows[i] = rows.at(i);
                emit dataChanged(index(i), index(i));
            }
            ++i;
        } else if (oldGroup < newGroup) {
            int end = i + 1;
            while (groupAt(m_rows, end) < newGroup)
                ++end;
            beginRemoveRows({}, i, end - 1);
            m_rows.remove(i, end - i);
            endRemoveRows();
        } else {
            int end = i + 1;
            while (groupAt(rows, end) < oldGroup)
                ++end;
            beginInsertRows({}, i, end - 1);
            m_rows.insert(i, end - i, QVariant{});
            while (i < end) {
                m_rows[i] = rows.at(i);
                ++i;
            }
            endInsertRows();
        }
    }
}

void FavoriteClassifications::nextBatch()
{
    if (m_snapshotChanged) {
        begin();
        return;
    }
    if (!m_missing.isEmpty() && m_definition.value("visible").toBool(true)) {
        m_stage = Stage::Facts;
        m_batch = m_missing.mid(0, 50);
        m_missing.remove(0, m_batch.size());
        m_request = m_api.favoriteAudioFacts(m_batch);
        if (m_request) {
            emit changed();
            return;
        }
        m_error = tr("部分歌曲的分类信息加载失败");
    }
    rebuild();
}
void FavoriteClassifications::rebuild()
{
    m_working = true;
    auto *watcher = new QFutureWatcher<Result>(m_consumer);
    connect(watcher, &QFutureWatcher<Result>::finished, m_consumer, [this, watcher] {
        watcher->setParent(this);
        watcher->deleteLater();
        if (m_session != m_api.sessionRevision())
            return;
        m_working = false;
        auto result = watcher->future().takeResult();
        // Reuse per-song work even if an acknowledgement or another heart
        // changed the snapshot. Do not extend the original cache deadline.
        for (auto it = result.matched.begin(); it != result.matched.end(); ++it)
            m_cache.update(it.key(), std::move(it.value()));
        if (m_snapshotChanged) {
            begin();
            return;
        }
        publish(std::move(result));
        emit changed();
    });
    watcher->setFuture(QtConcurrent::run(&m_worker, &FavoriteClassifications::classify,
                                         m_source.rows(), m_definition, std::exchange(m_facts, {}),
                                         m_selected.key));
    emit changed();
}

void FavoriteClassifications::accept(quint64 ticket, const QByteArray &bytes)
{
    if (!m_started || !ticket || m_session != m_api.sessionRevision())
        return;
    if (const auto id = m_coverRequests.take(ticket)) {
        m_covers.insert(id, QJsonDocument::fromJson(bytes).object().value("cover_url").toString());
        emit coverChanged(id);
        pumpCovers();
        return;
    }
    if (ticket == m_cardRequest) {
        m_cardRequest = 0;
        acceptSongs(QJsonDocument::fromJson(bytes).object());
        return;
    }
    if (ticket != m_request)
        return;
    m_request = 0;
    const auto result = QJsonDocument::fromJson(bytes).object();
    switch (m_stage) {
    case Stage::Definitions: {
        const bool unchanged = !m_definition.isEmpty() && result.value("visible").toBool(true) &&
                               result.value("version").toInteger() > 0 &&
                               result.value("version") == m_definition.value("version") &&
                               result.value("cards").toArray().isEmpty();
        if (!unchanged)
            m_definition = result;
        const auto ttl = qBound(0LL, result.value("sync_seconds").toInteger(), 86400LL) * 1000;
        m_sync = QDeadlineTimer(ttl);
        if (const auto account = m_api.currentAccountUserId()) {
            // Keep the version for conditional sync after the refresh deadline.
            const auto now = QDateTime::currentMSecsSinceEpoch();
            auto definition = m_definition;
            definition.insert("sync_until", now + ttl);
            save(account, {{"definitions", now + FactLifetime, definition}});
        }
        showServerCards();
        break;
    }
    case Stage::Facts: {
        QList<FavoriteClassificationCache::Entry> entries;
        const auto expires = QDateTime::currentMSecsSinceEpoch() + FactLifetime;
        for (const auto &value : result.value("items").toArray()) {
            auto item = value.toObject();
            const auto id = item.value("id").toString().toLongLong();
            if (!m_batch.contains(id) || item.value("status").toInt(1) != 1)
                continue;
            item.remove("provider_extension");
            entries.append({QString::number(id), expires, item});
            m_cache.insert(id, item, FactLifetime, jsonValueCost(item));
            m_facts.insert(id, item);
            m_attempts.remove(id);
        }
        save(0, std::move(entries));
        for (auto id : std::as_const(m_batch))
            if (!m_facts.contains(id))
                ++m_attempts[id];
        nextBatch();
        break;
    }
    }
}

void FavoriteClassifications::acceptSongs(const QJsonObject &result)
{
    auto card = m_cards.value(m_cardKey);
    for (const auto &value : result.value("items").toArray()) {
        const auto id = value.toObject().value("id").toString().toLongLong();
        if (id > 0)
            card.ids.append(id);
    }
    if (const auto version = result.value("version").toInteger(); version > 0) {
        const auto key = cacheKey(card.key, version);
        m_server.insert(key, card.ids, FactLifetime, 1 + card.ids.size() * sizeof(qint64));
        if (const auto account = m_api.currentAccountUserId()) {
            QJsonArray ids;
            for (auto id : std::as_const(card.ids))
                ids.append(id);
            save(account, {{"songs:" + key,
                            QDateTime::currentMSecsSinceEpoch() + FactLifetime,
                            {{"ids", ids}}}});
        }
    }
    apply(card);
}

void FavoriteClassifications::fail(quint64 ticket, const QByteArray &bytes)
{
    if (!m_started || !ticket || m_session != m_api.sessionRevision())
        return;
    if (m_coverRequests.remove(ticket)) {
        pumpCovers();
        return;
    }
    if (ticket == m_cardRequest) {
        m_cardRequest = 0;
        m_cardError = ApiClient::errorMessage(bytes, tr("暂时无法获取这组歌曲"));
        emit changed();
        return;
    }
    if (ticket != m_request)
        return;
    m_request = 0;
    m_error = ApiClient::errorMessage(
        bytes, m_stage == Stage::Facts ? tr("部分歌曲的分类信息加载失败") : tr("智能分类加载失败"));
    if (m_stage == Stage::Facts) {
        for (auto id : std::as_const(m_batch))
            ++m_attempts[id];
        nextBatch();
    } else
        emit changed();
}
void FavoriteClassifications::retry()
{
    if (!m_open || loading())
        return;
    if (!m_source.complete()) {
        m_source.refresh();
        begin();
    } else {
        m_attempts.clear();
        begin();
    }
}
void FavoriteClassifications::choose(const QString &key)
{
    if (!m_open)
        return;
    if (key.isEmpty()) {
        cancelDialogWork();
        apply({});
        return;
    }
    if (!m_cards.contains(key) || key == pendingKey())
        return;
    if (const auto ticket = std::exchange(m_cardRequest, 0))
        m_api.cancel(ticket);
    auto card = m_cards.value(key);
    if (card.ids.isEmpty() && card.version > 0) {
        if (auto ids = m_server.lookup(cacheKey(key, card.version))) {
            card.ids = *ids;
            apply(card);
            return;
        }
    }
    if (!card.ids.isEmpty()) {
        apply(card);
        return;
    }
    m_cardKey = key;
    m_cardRequest = m_api.favoriteClassSongs(card.type, card.name);
    m_cardError = m_cardRequest ? QString() : tr("暂时无法获取这组歌曲");
    emit changed();
}
void FavoriteClassifications::apply(Card card)
{
    m_selectedRow = card.row;
    m_selected = std::move(card);
    m_cardKey.clear();
    m_cardError.clear();
    emit selectionChanged();
    emit changed();
    emit applied();
}
QList<qsizetype> FavoriteClassifications::selectedIndices() const
{
    auto positions = m_snapshotChanged ? QHash<qint64, qsizetype>{} : m_positions;
    if (positions.isEmpty()) {
        const auto &rows = m_source.rows();
        for (qsizetype i = 0; i < rows.size(); ++i) {
            const auto id =
                rows.at(i).toObject().value("song").toObject().value("id").toString().toLongLong();
            if (id > 0 && !positions.contains(id))
                positions.insert(id, i);
        }
    }
    QList<qsizetype> result;
    QSet<qint64> seen;
    for (auto id : m_selected.ids) {
        const auto index = positions.value(id, -1);
        if (index >= 0 && !seen.contains(id)) {
            result.append(index);
            seen.insert(id);
        }
    }
    return result;
}

// Only mounted rows ask for art. Resolve the local song first, then fall back
// to the concept CDN. Both reads share a small, cancellable concurrency limit.
void FavoriteClassifications::requestCover(qint64 id)
{
    if (!m_open || id <= 0 || m_covers.contains(id))
        return;
    if (!m_coverConsumer)
        m_coverConsumer = new QObject(this);
    m_covers.insert(id, {});
    m_coverQueue.append(id);
    pumpCovers();
}
void FavoriteClassifications::pumpCovers()
{
    while (m_open && !m_coverQueue.isEmpty() && m_reading + m_coverRequests.size() < 3) {
        const auto id = m_coverQueue.takeFirst();
        ++m_reading;
        auto loaded = [this, id, guard = m_coverConsumer](const QList<QJsonObject> &songs,
                                                          const QString &) {
            if (!guard)
                return;
            --m_reading;
            auto url = songs.value(0).value("cover_url").toString();
            if (!url.isEmpty()) {
                m_covers.insert(id, url);
                emit coverChanged(id);
            } else if (const auto ticket = m_api.favoriteAudioCover(id))
                m_coverRequests.insert(ticket, id);
            QTimer::singleShot(0, guard, [this] { pumpCovers(); });
        };
        if (!m_snapshotChanged && m_positions.contains(id))
            m_source.requestSongs(m_positions.value(id), 1, m_coverConsumer, loaded);
        else
            loaded({}, {});
    }
}
} // namespace EchoMusic
