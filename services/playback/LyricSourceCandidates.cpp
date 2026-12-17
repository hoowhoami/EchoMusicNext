#include "LyricSourceController.h"
#include "LyricExtensions.h"
#include "CacheCost.h"
#include <QTimer>
#include <algorithm>

namespace EchoMusic
{
void LyricSourceController::clearOffers()
{
    delete m_listJob.data();
    m_listJob = nullptr;
    for (const auto &row : std::as_const(m_offers))
        m_cache.remove(row.id);
    m_offers.clear();
    for (int i = m_candidates.size() - 1; i >= 0; --i) {
        const auto &id = m_candidates[i].id;
        if (!id.startsWith("plugin-list/") || id == m_currentId ||
            (m_pluginCandidate && id == m_pluginCandidate->id))
            continue;
        m_cache.remove(id);
        beginRemoveRows({}, i, i);
        m_candidates.removeAt(i);
        if (m_selected == i)
            m_selected = -1;
        else if (m_selected > i)
            --m_selected;
        endRemoveRows();
    }
}
void LyricSourceController::discoverOffers(bool force)
{
    clearOffers();
    if (!m_selectionOpen || !hasTrack() || !m_extensions->hasProviders())
        return;
    m_listJob =
        m_extensions->list(m_track, force, this, [this](QList<LyricExtensions::Offer> offers) {
            m_listJob = nullptr;
            if (!m_selectionOpen || m_revision != m_api.sessionRevision())
                return;
            for (const auto &offer : offers) {
                if (!m_extensions->contains(offer.key, offer.revision))
                    continue;
                Candidate row;
                row.id = offer.key;
                row.title = offer.title;
                row.artist = m_track.artist;
                row.source = offer.source;
                row.wordTimed = offer.wordTimed;
                row.scrollable = offer.scrollable;
                m_offers.append(row);
            }
            appendOffers();
            // Keep a preview across a provider refresh only while its exact
            // version still exists. The playing document has its own lifetime.
            const bool browsing = !m_activatePending && !m_applyPending;
            const bool expired =
                browsing && selected() && selected()->id.startsWith("plugin-list/") &&
                std::none_of(m_offers.cbegin(), m_offers.cend(),
                             [this](const auto &row) { return row.id == selected()->id; });
            if (expired && selected()->id != m_currentId) {
                m_cache.remove(selected()->id);
                beginRemoveRows({}, m_selected, m_selected);
                m_candidates.removeAt(m_selected);
                m_selected = -1;
                endRemoveRows();
            }
            if (browsing && (expired || !selected())) {
                m_selected = initialPreviewRow();
                if (expired || selected()) {
                    previewSelected();
                    return;
                }
            }
            emit changed();
        });
}
int LyricSourceController::initialPreviewRow() const
{
    // A remembered provider may arrive after the online results. Waiting is
    // preview-only: a missing version must never overwrite the saved choice.
    for (const auto &id : {m_currentId, m_manualId}) {
        if (id.isEmpty())
            continue;
        if (id.startsWith("plugin-list/")) {
            if (listing())
                return -1;
            if (std::none_of(m_offers.cbegin(), m_offers.cend(),
                             [&](const auto &row) { return row.id == id; }))
                continue;
        }
        for (int i = 0; i < m_candidates.size(); ++i)
            if (m_candidates[i].id == id)
                return i;
    }
    if (loading())
        return -1;
    int fallback = -1;
    for (int i = 0; i < m_candidates.size(); ++i) {
        const auto &id = m_candidates[i].id;
        if (id.startsWith("plugin-list/"))
            continue;
        if (id == m_recommendedId && automaticSearch())
            return i;
        if (fallback < 0 || m_candidates[fallback].id == "embedded")
            fallback = i;
    }
    return fallback;
}
// Append after the host has chosen a default. A list-only row is never an
// implicit selection, even if the online catalog is empty or unavailable.
void LyricSourceController::appendOffers()
{
    if (!m_selectionOpen || m_offers.isEmpty())
        return;
    QHash<QString, int> present;
    for (int i = 0; i < m_candidates.size(); ++i)
        present.insert(m_candidates[i].id, i);
    QList<Candidate> extra;
    for (const auto &row : std::as_const(m_offers)) {
        const int i = present.value(row.id, -1);
        if (i < 0) {
            extra.append(row);
            continue;
        }
        auto &existing = m_candidates[i];
        if (existing.title == row.title && existing.wordTimed == row.wordTimed &&
            existing.scrollable == row.scrollable)
            continue;
        existing.title = row.title;
        existing.wordTimed = row.wordTimed;
        existing.scrollable = row.scrollable;
        emit dataChanged(index(i), index(i));
    }
    if (extra.isEmpty())
        return;
    beginInsertRows({}, m_candidates.size(), m_candidates.size() + extra.size() - 1);
    m_candidates.append(extra);
    endInsertRows();
}
void LyricSourceController::previewOffer(const QString &id)
{
    m_downloadId = id;
    const auto revision = m_parseRevision;
    m_parseJob =
        m_extensions->load(m_track, id, this, [this, revision, id](LyricExtensions::Result result) {
            if (revision != m_parseRevision || m_revision != m_api.sessionRevision() ||
                !selected() || selected()->id != id)
                return;
            m_parseJob = nullptr;
            if (result.key != id || !m_extensions->contains(id, result.revision) ||
                result.lyrics.isEmpty()) {
                m_error = tr("插件歌词暂不可用，请重新选择或重新匹配");
                m_activatePending = m_applyPending = m_restorePending = false;
                emit changed();
                return;
            }
            acceptParsed(result.lyrics);
        });
}
void LyricSourceController::providersChanged(const QString &key, bool automatic)
{
    if (!hasTrack())
        return;
    const auto prefix = key + '/';
    const bool selectedProvider = selected() && selected()->id.startsWith(prefix);
    if (selectedProvider) {
        ++m_parseRevision;
        delete m_parseJob.data();
        m_parseJob = nullptr;
        m_preview.clear();
        m_activatePending = m_applyPending = m_restorePending = false;
    }
    const bool manual = m_manualId.startsWith(prefix);
    const bool active = m_currentId.startsWith(prefix);
    if (manual)
        m_manualCandidate.reset();
    if (m_pluginCandidate && m_pluginCandidate->id.startsWith(prefix)) {
        m_pluginCandidate.reset();
        m_pluginLyrics = {};
        m_pluginRevision.clear();
    }
    if (active) {
        m_currentId.clear();
        m_baseLyrics = {};
        m_state = manual ? "error" : "empty";
        if (manual)
            m_error = tr("已选插件歌词暂不可用，请重新选择或使用智能推荐");
        publishEffective();
    }
    // Rebuilding the catalog must not cancel an unrelated preview or lose
    // its selection when another provider is disabled or replaced.
    const bool keep = !selectedProvider && selected() && selected()->id.startsWith("plugin-list/");
    const auto previous = keep ? *selected() : Candidate{};
    const auto document = keep ? cachedLyrics(previous.id) : QJsonObject{};
    discoverOffers(false);
    if (keep && !selected() && m_selectionOpen) {
        beginInsertRows({}, m_candidates.size(), m_candidates.size());
        m_selected = m_candidates.size();
        m_candidates.append(previous);
        endInsertRows();
        if (!document.isEmpty())
            m_cache.insert(previous.id, document, decltype(m_cache)::NoExpiry,
                           jsonValueCost(document) * 2);
    }
    notifyRows();
    if (manual || (m_manualId.isEmpty() && (automatic || active))) {
        const auto generation = m_generation;
        QTimer::singleShot(0, this, [this, generation] {
            if (generation == m_generation && hasTrack() && !m_applyPending)
                beginAutomatic(true, true);
        });
    }
}
} // namespace EchoMusic
