#pragma once
#include <QHash>
#include <QSet>
#include <QString>
#include <QStringList>
#include <optional>
#include <utility>

namespace EchoMusic
{
/// Refresh publication policy, independent of transport, row type and storage.
/// The domain owns pending rows (normally SQL references), errors and requests.
/// A token belongs to one account session and one exact resource/query scope.
class SnapshotRefresh final
{
public:
    using Token = quint64;
    enum class Result
    {
        Ignored,
        Retained,
        Published,
        Outdated
    };
    struct Start
    {
        Token token;
        bool clear;
    };
    bool sameScope(quint64 session, const QString &source) const
    {
        return m_bound && session == m_session && source == m_source;
    }
    Start begin(quint64 session, const QString &source, bool hasSnapshot)
    {
        const bool same = sameScope(session, source);
        if (!same) {
            m_removed.clear();
            m_version.reset();
        }
        m_seenRemoved.clear();
        m_session = session;
        m_source = source;
        m_bound = m_active = true;
        m_retaining = same && hasSnapshot;
        return {++m_token, !same};
    }
    bool accepts(Token token) const
    {
        return m_active && token == m_token;
    }
    /// Still the latest attempt, including its synchronous commit callback.
    bool isCurrent(Token token) const
    {
        return m_bound && token == m_token;
    }
    bool retaining() const
    {
        return m_retaining;
    }
    bool active() const
    {
        return m_active;
    }
    /// Hide/cancel/error retires callbacks, never the accepted snapshot or ACKs.
    void cancel()
    {
        ++m_token;
        m_active = false;
        m_seenRemoved.clear();
    }
    void reset()
    {
        cancel();
        m_bound = m_retaining = false;
        m_source.clear();
        m_removed.clear();
        m_version.reset();
    }
    void observeVersion(std::optional<quint64> version)
    {
        advanceVersion(version);
    }
    void remove(const QStringList &ids, std::optional<quint64> version = {})
    {
        for (const auto &id : ids)
            if (!id.isEmpty())
                m_removed.insert(id, Removal{version, m_token});
        advanceVersion(version);
    }
    /// Some providers return the batch revision separately from the removed IDs.
    void confirmRemovalVersion(quint64 version)
    {
        if (!version)
            return;
        for (auto &removal : m_removed)
            if (!removal.version)
                removal.version = version;
        advanceVersion(version);
    }
    /// A confirmed add is a new mutation; it may intentionally restore an ID.
    void restore(const QStringList &ids, std::optional<quint64> version = {})
    {
        for (const auto &id : ids)
            m_removed.remove(id);
        advanceVersion(version);
    }
    bool allows(const QString &id, std::optional<quint64> version = {}) const
    {
        const auto found = m_removed.constFind(id);
        return found == m_removed.cend() ||
               (version && found->version && *version > *found->version);
    }
    /// For domains that discard removed memberships before building SQL refs.
    /// Remember only guarded keys, so a filtered row is not mistaken for an
    /// authoritative absence when the complete snapshot is later published.
    bool admit(const QString &id, std::optional<quint64> version = {})
    {
        if (m_removed.contains(id))
            m_seenRemoved.insert(id);
        return allows(id, version);
    }
    /// Input is a complete prefix/snapshot in domain order, not an HTTP page.
    /// A cached refresh publishes only its complete replacement; cold reads
    /// may publish prefixes. sourceComplete=false accepts a complete loaded
    /// extent while keeping the enumeration token and observed ACK keys alive
    /// for lazy pagination; only full EOF can confirm absence. No rich row
    /// copies are kept by this component.
    template <class Rows, class Key, class Commit>
    Result publish(Token token, const Rows &rows, bool complete, std::optional<quint64> version,
                   Key key, Commit commit, bool sourceComplete = true)
    {
        if (!accepts(token))
            return Result::Ignored;
        if (version && m_version && *version < *m_version)
            return Result::Outdated;
        if (m_retaining && !complete)
            return Result::Retained;
        Rows filtered = rows;
        QSet<QString> observed = m_seenRemoved;
        if (!m_removed.isEmpty()) {
            filtered = {};
            for (const auto &row : rows) {
                const QString id = key(row);
                observed.insert(id);
                if (allows(id, version))
                    filtered.append(row);
            }
        }
        if (complete) {
            // Retire before commit: model notifications may synchronously
            // switch account, start another refresh or acknowledge a mutation.
            m_active = !sourceComplete;
            m_retaining = false;
            advanceVersion(version);
            for (auto it = m_removed.begin(); it != m_removed.end();) {
                const bool newer = version && it->version && *version > *it->version;
                const bool absent = sourceComplete && token > it->token &&
                                    !observed.contains(it.key()) &&
                                    (!version || !it->version || *version >= *it->version);
                if (newer || absent)
                    it = m_removed.erase(it);
                else
                    ++it;
            }
        }
        if (!sourceComplete) {
            for (const auto &id : observed)
                if (m_removed.contains(id))
                    m_seenRemoved.insert(id);
        }
        commit(std::move(filtered));
        // Do not access this after commit; its owner may have been destroyed.
        return Result::Published;
    }

    /// Atomic read-only aggregates (metadata with several related lists).
    /// Member removals require the keyed rows overload, never this shortcut.
    template <class Commit>
    Result publishValue(Token token, bool complete, std::optional<quint64> version, Commit commit)
    {
        if (!m_removed.isEmpty())
            return Result::Ignored;
        return publish(
            token, QStringList{}, complete, version, [](const auto &id) { return id; },
            [commit = std::move(commit)](auto) { commit(); });
    }

private:
    struct Removal
    {
        std::optional<quint64> version;
        Token token;
    };
    void advanceVersion(std::optional<quint64> version)
    {
        if (version && (!m_version || *version > *m_version))
            m_version = version;
    }
    QString m_source;
    quint64 m_session = 0;
    Token m_token = 0;
    bool m_bound = false, m_active = false, m_retaining = false;
    std::optional<quint64> m_version;
    QHash<QString, Removal> m_removed;
    QSet<QString> m_seenRemoved;
};
} // namespace EchoMusic
