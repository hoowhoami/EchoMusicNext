#include "ArtistSection.h"
#include <QJsonDocument>
#include <QTextDocumentFragment>

namespace EchoMusic
{
ArtistSection::ArtistSection(Tab tab, ApiClient &api, PlaybackService &playback,
                             RouteContext &route, bool network, QObject *parent)
    : QObject(parent), m_tab(tab), m_api(api), m_route(route), m_network(network)
{
    if (tab != Tab::Profile) {
        m_songs = new SongCatalogModel(this);
        m_actions = new SongCatalogActions(*m_songs, playback, this);
        m_songs->enableSessionStorage();
        connect(m_songs, &SongCatalogModel::storageFailed, this, [this](const QString &message) {
            m_error = message;
            emit changed();
        });
        connect(m_songs, &SongCatalogModel::storageReadyChanged, this, [this] {
            if (m_page == 1 && active() && m_songs->storageReady())
                activate();
            emit changed();
        });
        connect(m_songs, &SongCatalogModel::cacheInvalidated, this, [this] {
            cancel();
            clearFeed();
            activate();
        });
    }
    connect(&api, &ApiClient::succeeded, this,
            [this](quint64 id, const QByteArray &data) { finish(id, data, false); });
    connect(&api, &ApiClient::failed, this,
            [this](quint64 id, int, const QByteArray &data) { finish(id, data, true); });
    connect(&api, &ApiClient::sessionChanged, this, [this] {
        cancel();
        m_facts.clear();
        m_words.clear();
        m_word = -1;
        emit wordsChanged();
        m_infoLoaded = m_authorLoaded = m_wordsLoaded = false;
        clearFeed();
        activate();
        emit changed();
    });
    connect(&route, &RouteContext::activeChanged, this, &ArtistSection::activate);
    connect(&route, &RouteContext::queryChanged, this, &ArtistSection::activate);
    connect(&api, &ApiClient::closed, this, &ArtistSection::shutdown);
    activate();
}
ArtistSection::~ArtistSection()
{
    shutdown();
}
void ArtistSection::shutdown()
{
    m_network = false;
    cancel();
    if (m_songs)
        m_songs->setMetadataActive(false);
    disconnect(&m_api, nullptr, this, nullptr);
    disconnect(&m_route, nullptr, this, nullptr);
}
void ArtistSection::setDialogVisible(bool visible)
{
    if (m_tab == Tab::Words || m_dialogVisible == visible)
        return;
    m_dialogVisible = visible;
    activate();
}
bool ArtistSection::active() const
{
    if (!m_network || !m_route.active())
        return false;
    const auto key = m_route.query().value("tab").toString();
    return (m_tab == Tab::Profile && m_dialogVisible) || (m_tab == Tab::Words && key == "words") ||
           (m_tab == Tab::Memory && m_dialogVisible && signedIn());
}
void ArtistSection::cancel()
{
    const auto ids = m_pending.keys();
    m_pending.clear();
    m_publication.cancel();
    for (auto id : ids)
        m_api.cancel(id);
}
void ArtistSection::clearFeed()
{
    m_more = false;
    m_page = 1;
    m_error.clear();
    if (m_songs)
        m_songs->clear();
}
void ArtistSection::start(quint64 id, Kind kind)
{
    if (id)
        m_pending.insert(id, kind);
    else
        m_error = tr("歌手资料请求未能启动");
}
void ArtistSection::activate()
{
    if (m_songs)
        m_songs->setMetadataActive(m_tab != Tab::Memory && active());
    if (!active()) {
        cancel();
        emit changed();
        return;
    }
    if (loading() || !m_error.isEmpty())
        return;
    const auto id = m_route.resourceId().toULongLong();
    m_session = m_api.sessionRevision();
    if (m_tab == Tab::Profile) {
        if (!m_infoLoaded)
            start(m_api.artistInfo(id), Info);
        if (!m_authorLoaded)
            start(m_api.artistAuthor(id), Author);
    } else if (m_tab == Tab::Words && !m_wordsLoaded) {
        start(m_api.artistSongHotword(id), Words);
    } else if (m_page == 1)
        more();
    emit changed();
}
void ArtistSection::retry()
{
    if (!active() || loading())
        return;
    m_error.clear();
    if (m_songs && m_songs->retryStorage()) {
        emit changed();
        return;
    }
    if (m_page > 1)
        more();
    else
        activate();
}
void ArtistSection::selectWord(int index)
{
    if (!active() || index < 0 || index >= m_words.size() || index == m_word)
        return;
    cancel();
    m_word = index;
    m_facts.remove("total");
    clearFeed();
    more();
    emit changed();
}
void ArtistSection::more()
{
    if (!active() || loading() || !m_songs || !m_songs->storageReady() || !m_error.isEmpty() ||
        (!m_more && m_page > 1))
        return;
    const auto id = m_route.resourceId().toULongLong();
    const auto word = m_word >= 0 ? m_words.at(m_word).toMap().value("word").toString() : QString();
    if (m_tab == Tab::Words && word.isEmpty())
        return;
    const auto source = (m_tab == Tab::Memory ? "queue:artist-memory:" : "queue:artist-word:") +
                        m_route.resourceId() + ":" + word;
    m_session = m_api.sessionRevision();
    m_token = m_publication.begin(m_session, source, false).token;
    m_actions->setQueueContext(m_tab == Tab::Memory ? tr("足迹") : tr("热词 · %1").arg(word),
                               source);
    if (m_tab == Tab::Words)
        start(m_api.artistSongHotwordSongs(id, m_page, 100, word), Tracks);
    else
        start(m_page == 1 ? m_api.artistMemory(id) : m_api.artistMemoryListened(id, m_page, 50),
              Tracks);
    emit changed();
}
void ArtistSection::finish(quint64 id, const QByteArray &bytes, bool failed)
{
    if (!m_pending.contains(id))
        return;
    const auto kind = m_pending.take(id);
    if (!active() || m_session != m_api.sessionRevision())
        return;
    const auto doc = QJsonDocument::fromJson(bytes);
    if (failed || !doc.isObject()) {
        const auto fallback = m_tab == Tab::Memory  ? tr("足迹加载失败")
                              : m_tab == Tab::Words ? tr("热词加载失败")
                                                    : tr("歌手资料加载失败");
        m_error = failed ? ApiClient::errorMessage(bytes, fallback) : fallback;
        if (m_songs)
            m_songs->finishCacheRecovery();
        emit changed();
        return;
    }
    auto value = doc.object();
    switch (kind) {
    case Info: {
        m_infoLoaded = true;
        value.remove("provider_extension");
        const auto html = value.take("biography").toString();
        // Never pass remote HTML, images or links to a rich text item.
        if (value["sections"].toArray().isEmpty() && !html.isEmpty())
            value["biography"] = QTextDocumentFragment::fromHtml(html).toPlainText();
        m_facts.insert("info", value.toVariantMap());
        break;
    }
    case Author: {
        m_authorLoaded = true;
        auto author = value["profiles"].toArray().at(0).toObject();
        author.remove("provider_extension");
        m_facts.insert("author", author.toVariantMap());
        break;
    }
    case Words: {
        m_wordsLoaded = true;
        m_words = value["words"].toArray().toVariantList();
        emit wordsChanged();
        m_facts.insert("sourceCount", value["source_count"].toVariant());
        for (int i = 0; i < m_words.size(); ++i)
            if (!m_words.at(i).toMap().value("word").toString().isEmpty()) {
                selectWord(i);
                break;
            }
        break;
    }
    case Tracks: {
        const auto items = value["items"].toArray();
        if (m_tab == Tab::Memory && m_page == 1)
            m_facts = value["stats"].toObject().toVariantMap();
        if (m_tab == Tab::Words)
            m_facts.insert("total", value["total"].toVariant());
        // The memory projection needs only the title, identity and listened flag.
        // Resolve playback metadata on the user's action, never per visible page.
        publishTracks(items);
        break;
    }
    }
    emit changed();
}
void ArtistSection::publishTracks(const QJsonArray &items)
{
    const auto size = m_tab == Tab::Memory ? 50 : 100;
    m_more = items.size() >= size && (m_facts.value("total").toLongLong() <= 0 ||
                                      m_page * size < m_facts.value("total").toLongLong());
    ++m_page;
    m_songs->finishCacheRecovery();
    m_publication.publish(
        m_token, items, true, {}, [](const auto &row) { return row.toObject()["id"].toString(); },
        [this](const auto &rows) { m_songs->appendSongs(rows); }, !m_more);
}
} // namespace EchoMusic
