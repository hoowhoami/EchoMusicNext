#include "DiscoveryService.h"
#include "RouteController.h"
#include <QJsonDocument>
#include <limits>
namespace EchoMusic
{
QString DiscoveryService::feedQueueKey(quint32 card, const QString &tag) const
{
    return RecommendationFeed::key(card, tag);
}
QString DiscoveryService::preparingFeed() const
{
    for (auto *item : m_feeds)
        if (item->preparingPlay())
            return item->queueKey();
    return {};
}
RecommendationFeed *DiscoveryService::feed(quint32 card, const QString &tag, const QString &title,
                                           const QString &description)
{
    if (m_closed || (card != 3103 || tag.isEmpty()))
        return nullptr;
    const auto key = feedQueueKey(card, tag);
    m_feedUsage[key] = ++m_feedClock;
    if (auto *existing = m_feeds.value(key)) {
        existing->setNetworkEnabled(m_networkEnabled);
        return existing;
    }
    // A maximum of eight SQL-backed feed handles; visible/current playback
    // sources are pinned. Cached QML routes never retain a second source copy.
    while (m_feeds.size() >= 8) {
        QString victim;
        quint64 oldest = std::numeric_limits<quint64>::max();
        for (auto it = m_feeds.cbegin(); it != m_feeds.cend(); ++it)
            if (!it.value()->inUse() && m_feedUsage.value(it.key()) < oldest) {
                victim = it.key();
                oldest = m_feedUsage.value(it.key());
            }
        if (victim.isEmpty())
            return nullptr;
        delete m_feeds.take(victim);
        m_feedUsage.remove(victim);
    }
    const auto label = title.isEmpty() ? tr("曲风盲盒·随机心动") : title;
    auto *result = new RecommendationFeed(m_api, m_playback, card, tag, label, description, this);
    m_feeds.insert(key, result);
    connect(result, &RecommendationFeed::changed, this, &DiscoveryService::changed);
    result->setNetworkEnabled(m_networkEnabled);
    return result;
}
RecommendationFeed *DiscoveryService::recommendationFeed(QObject *owner)
{
    auto *context = qobject_cast<RouteContext *>(owner);
    if (!context)
        return nullptr;
    const auto card = context->resourceId().toUInt();
    auto *result = feed(card, context->query().value("tag").toString(),
                        context->query().value("label").toString(),
                        context->query().value("description").toString());
    if (result)
        result->addViewer(context);
    return result;
}
void DiscoveryService::playFeed(quint32 card, const QString &tag, const QString &title,
                                const QString &description, int first, int count, int songOffset)
{
    const auto key = feedQueueKey(card, tag);
    for (auto *item : m_feeds)
        if (item->queueKey() != key)
            item->cancelPlay();
    if (auto *result = feed(card, tag, title, description)) {
        auto *preview = m_recommendationCards.find(QString::number(card));
        result->playPreview(preview ? preview->collection() : nullptr, first, count, songOffset);
    }
}
void DiscoveryService::initializeCards()
{
    auto add = [this](const QString &key, const QString &title, SongCatalogModel *model = nullptr,
                      SongCatalogActions *actions = nullptr) {
        auto *card = new RecommendationCard(key, title, m_playback, model, actions, this);
        m_recommendationCards.add(card);
        connect(card->groups(), &RecommendationItemsModel::invalidated, this, [this, card] {
            card->setState(Idle);
            refreshCard(card->key());
        });
        if (!model && key != "new")
            connect(card->collection(), &SongCatalogModel::cacheInvalidated, this, [this, card] {
                card->setState(Idle);
                refreshCard(card->key());
            });
        connect(card, &RecommendationCard::changed, this, [card] {
            if (card->status() == Ready || card->status() == Error)
                card->collection()->finishCacheRecovery();
        });
    };
    add("fm", tr("私人 FM"));
    add("daily", tr("每日推荐"), &m_dailySongs, &m_dailyActions);
    add("3001", tr("私人专属好歌"));
    add("style", tr("风格推荐"), &m_styleSongs, &m_styleActions);
    add("new", tr("新歌速递"));
    connect(newSongsCard(), &RecommendationCard::changed, this, [this] {
        newSongsCard()->collection()->setMetadataActive(m_networkEnabled &&
                                                        (m_activePage == "new-song" ||
                                                         m_activePage == "recommendation-detail" ||
                                                         m_cardDemand.contains("new")));
    });
    connect(newSongsCard(), &RecommendationCard::songsRequested, this,
            [this](RecommendationCard *card, bool append) {
                if (newSongsCard()->tabCard() == card)
                    requestCard(card, append);
            });
    for (const auto &[id, title] :
         QList<QPair<QString, QString>>{{"3014", tr("喜欢这首歌的 TA 也喜欢")},
                                        {"3005", tr("潮流尝鲜")},
                                        {"3004", tr("小众宝藏佳作")},
                                        {"3006", tr("VIP 专属推荐")},
                                        {"3103", tr("曲风盲盒·随机心动")},
                                        {"3102", tr("喜欢「…」的 TA 也喜欢")},
                                        {"3107", tr("概念免费听")},
                                        {"3101", tr("概念 er 新推")}})
        add(id, title);
    m_recommendationCards.setPreferences(nullptr);
    connect(this, &DiscoveryService::changed, this, [this] {
        for (const auto &[key, part] :
             QList<QPair<QString, Part>>{{"style", Style}, {"daily", Daily}}) {
            auto *card = m_recommendationCards.find(key);
            if (card->status() != m_states[part] || card->errorMessage() != m_errors[part])
                card->setState(m_states[part], m_errors[part]);
        }
    });
}
void DiscoveryService::setDetailCard(const QString &key)
{
    auto *next = m_recommendationCards.find(key);
    if (m_detailCard != next) {
        cancelCardRequests();
        cancel(Daily);
        cancel(Style);
        if (m_detailCard)
            activateCard(m_detailCard->key(), false);
    }
    m_detailCard = next;
    emit changed();
}
void DiscoveryService::activateCard(const QString &key, bool active)
{
    auto *card = m_recommendationCards.find(key);
    if (!card || m_closed)
        return;
    if (active) {
        m_cardDemand.insert(key);
        card->collection()->setMetadataActive(m_networkEnabled);
        if (card->status() == Idle)
            requestCard(card->tabCard());
    } else {
        m_cardDemand.remove(key);
        card->collection()->setMetadataActive(false);
    }
}
void DiscoveryService::refreshCard(const QString &key)
{
    auto *card = m_recommendationCards.find(key);
    if (!card || m_closed)
        return;
    card = card->tabCard();
    bool recovered = card->groups()->retryRead();
    recovered = card->collection()->retryStorage() || recovered;
    if (recovered) {
        card->setState(Ready);
        return;
    }
    requestCard(card->tabCard());
}
void DiscoveryService::requestCard(RecommendationCard *card, bool append)
{
    if (m_closed || !m_networkEnabled ||
        (m_activePage != "home" && m_activePage != "recommendation-detail" &&
         m_activePage != "new-song"))
        return;
    if (card->key() == "fm") {
        card->setState(Ready);
        return;
    }
    int inFlight = m_cardPending.size();
    for (const auto &pending : m_pending)
        if (pending.part == Daily || pending.part == Style)
            ++inFlight;
    if (inFlight >= 3 && card->status() != Loading)
        return;
    if (card->key() == "daily") {
        request(Daily);
        return;
    }
    if (card->key() == "style") {
        request(Style);
        return;
    }
    for (auto id : m_cardPending.keys())
        if (m_cardPending[id].first == card) {
            m_cardPending.remove(id);
            m_api.cancel(id);
        }
    // At most three independent card requests. A completed batch admits the next
    // currently visible demand; offscreen cards never trigger eager full loading.
    if (m_cardPending.size() >= 3) {
        card->setState(Idle);
        return;
    }
    const bool newSongs = card->key() == "new" || card->key().startsWith("new:");
    if (newSongs)
        card->beginPage(append);
    else
        card->setState(Loading);
    const auto id = newSongs ? m_api.newSongCatalog(card->rankId(), append ? card->nextPage() : 1)
                             : m_api.discoveryCard(card->key().toUInt(), {});
    if (id)
        m_cardPending.insert(id, {card, m_api.sessionRevision()});
    else
        card->setState(Error, tr("请求未能启动"));
}
void DiscoveryService::cancelCardRequests()
{
    for (auto id : m_cardPending.keys()) {
        auto *card = m_cardPending[id].first;
        m_api.cancel(id);
        card->cancelPage();
    }
    m_cardPending.clear();
}
bool DiscoveryService::acceptCard(quint64 id, const QByteArray &bytes)
{
    if (!m_cardPending.contains(id))
        return false;
    const auto pending = m_cardPending.take(id);
    if (m_closed || pending.second != m_api.sessionRevision())
        return true;
    auto o = QJsonDocument::fromJson(bytes).object();
    if (pending.first->key() == "new" || pending.first->key().startsWith("new:"))
        pending.first->acceptPage(o, pending.second);
    else
        pending.first->accept(o, pending.second);
    for (const auto &key : m_cardDemand) {
        auto *card = m_recommendationCards.find(key);
        if (card && card->status() == Idle)
            requestCard(card->tabCard());
    }
    return true;
}
bool DiscoveryService::failCard(quint64 id, const QString &message)
{
    if (!m_cardPending.contains(id))
        return false;
    const auto pending = m_cardPending.take(id);
    if (!m_closed && pending.second == m_api.sessionRevision())
        pending.first->setState(Error, message);
    for (const auto &key : m_cardDemand) {
        auto *card = m_recommendationCards.find(key);
        if (card && card->status() == Idle)
            requestCard(card->tabCard());
    }
    return true;
}
} // namespace EchoMusic
