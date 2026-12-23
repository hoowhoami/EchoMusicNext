#include "DomainAffinity.h"
#include "PlaybackNetwork.h"
#include "SettingsKeys.h"
#include "PlaybackSourceRequest.h"
#include <QDesktopServices>
#include <QHostAddress>
#include <QJsonArray>
#include <QRegularExpression>
#include <QtConcurrentRun>
#include <algorithm>
#include <limits>

namespace EchoMusic
{
namespace
{
constexpr qint64 threshold = 20;
constexpr bool defaultEnabled =
#ifdef Q_OS_MACOS
    false;
#else
    true;
#endif

QString domainOf(const QString &value, QString *suffix = nullptr)
{
    static const QRegularExpression address("^https?://[^/?#@]+",
                                            QRegularExpression::CaseInsensitiveOption);
    const auto match = address.match(value);
    const QUrl url(value, QUrl::StrictMode);
    const auto host = url.host(QUrl::EncodeUnicode).toLower();
    if (!match.hasMatch() || !url.isValid() || !url.userInfo().isEmpty() || !host.contains('.') ||
        !QHostAddress(host).isNull() || value.mid(match.capturedEnd()).startsWith('@'))
        return {};
    // QUrl normalization would conflate different escaped paths or signatures.
    if (suffix)
        *suffix = value.mid(match.capturedEnd());
    return host;
}

bool sameCloudFile(const QString &first, const QString &other, const QString &hash)
{
    // The cloud tracker can sign each CDN separately. Compare the timestamp,
    // file hash and any parameters, but always play the complete original URL.
    static const QRegularExpression path(
        R"(^/([0-9]{12})/[a-fA-F0-9]{32}/([a-fA-F0-9]{32})([?#].*)?$)");
    const auto a = path.match(first);
    const auto b = path.match(other);
    return a.hasMatch() && b.hasMatch() && a.capturedView(1) == b.capturedView(1) &&
           a.capturedView(2).compare(hash, Qt::CaseInsensitive) == 0 &&
           a.capturedView(2) == b.capturedView(2) && a.capturedView(3) == b.capturedView(3);
}

int count(const QVariantMap &entry, const QString &field)
{
    return qMax(0, entry.value(field).toInt());
}

qint64 total(const QVariantMap &domains)
{
    qint64 result = 0;
    for (const auto &entry : domains)
        result += count(entry.toMap(), "score");
    return result;
}
} // namespace

DomainAffinity::DomainAffinity(SettingsStore &settings, QObject *parent, Reader reader)
    : QObject(parent), m_settings(settings),
      m_reader(reader ? std::move(reader) : Reader(PlaybackNetwork::current)),
      m_scores(settings.value(SettingsKeys::Playback::DomainScores).toMap()),
      m_names(settings.value(SettingsKeys::Playback::DomainNetworkNames).toMap()),
      m_enabled(
          settings.value(SettingsKeys::Playback::DomainAffinityEnabled, defaultEnabled).toBool())
{
    m_deadline.setSingleShot(true);
    connect(&m_deadline, &QTimer::timeout, this, [this] { finishProbe({}); });
    connect(&m_worker, &QFutureWatcher<PlaybackNetwork::Identity>::finished, this, [this] {
        m_deadline.stop();
        finishProbe(m_worker.result());
    });
}

QString DomainAffinity::permission() const
{
#ifdef Q_OS_MACOS
    return PlaybackNetwork::permission();
#else
    return "authorized";
#endif
}

void DomainAffinity::requestPermission()
{
#ifdef Q_OS_MACOS
    PlaybackNetwork::requestPermission();
#endif
}

bool DomainAffinity::openSettings()
{
#ifdef Q_OS_MACOS
    return QDesktopServices::openUrl(
        QUrl("x-apple.systempreferences:com.apple.preference.security?Privacy_LocationServices"));
#else
    return false;
#endif
}

bool DomainAffinity::setEnabled(bool enabled)
{
    if (enabled && permission() != "authorized")
        return false;
    if (m_enabled != enabled) {
        m_enabled = enabled;
        m_settings.setValue(SettingsKeys::Playback::DomainAffinityEnabled, enabled);
        emit enabledChanged();
    }
    return true;
}

DomainAffinity::Probe DomainAffinity::prefetch()
{
    if (m_current)
        return m_current;
    // A timed out platform call may still own its worker. Never pile up calls.
    if (m_worker.isRunning())
        return {};
    m_current = std::make_shared<Network>();
    m_deadline.start(8000);
    m_worker.setFuture(QtConcurrent::run(m_reader));
    return m_current;
}

bool DomainAffinity::shouldWait(const Candidates &source) const
{
    return m_enabled && source.network && !source.network->ready && source.urls.size() > 1 &&
           std::any_of(m_scores.cbegin(), m_scores.cend(),
                       [](const QVariant &network) { return total(network.toMap()) > threshold; });
}

void DomainAffinity::rank(const Candidates &source, QJsonObject &payload) const
{
    if (!m_enabled || !source.network || source.network->key.isEmpty() || source.urls.size() < 2)
        return;
    const auto scores = m_scores.value(source.network->key).toMap();
    if (total(scores) <= threshold)
        return;
    QHash<QString, int> weights;
    QString expected;
    for (const auto &url : source.urls) {
        QString suffix;
        const auto host = domainOf(url, &suffix);
        if (host.isEmpty())
            return;
        if (weights.isEmpty())
            expected = suffix;
        else if (suffix != expected &&
                 (payload.value("source_kind") != "cloud" ||
                  !sameCloudFile(expected, suffix, payload.value("hash").toString())))
            return;
        weights.insert(url, count(scores.value(host).toMap(), "score"));
    }
    auto urls = source.urls;
    std::stable_sort(urls.begin(), urls.end(), [&](const QString &a, const QString &b) {
        return weights.value(a) > weights.value(b);
    });
    if (urls == source.urls)
        return;
    // A ranked backup can precede a primary. Keep every stream selector attached
    // to its original URL when projecting the ordered list for the plugin hook.
    const auto original = payload.value("sources").toArray();
    if (!original.isEmpty()) {
        QJsonArray sorted;
        for (const auto &url : urls) {
            const auto before = sorted.size();
            for (const auto &item : original)
                if (item.toObject().value("url").toString() == url)
                    sorted.append(item);
            if (before == sorted.size())
                sorted.append(QJsonObject{{"url", url}, {"audioTrackId", 0}});
        }
        payload["sources"] = sorted;
    }
    payload["urls"] = QJsonArray::fromStringList(urls);
    payload["backup_urls"] = QJsonArray{};
}

DomainAffinity::Attempt DomainAffinity::begin(const Candidates &source, const QString &url)
{
    if (!source.network || !source.urls.contains(url))
        return {};
    return {source.network, domainOf(url)};
}

void DomainAffinity::progress(Attempt &attempt)
{
    if (!attempt.failed)
        observe(attempt, true);
}

void DomainAffinity::failure(Attempt &attempt, const QJsonObject &event)
{
    if (!attempt.network || attempt.failed)
        return;
    static const QRegularExpression excluded(
        "abort|supersed|cancel|stale|output|device|dsp|filter|seek|source switch (?:timed "
        "out|preparation unavailable|preparation timed out)|active decoder stopped",
        QRegularExpression::CaseInsensitiveOption);
    if (excluded.match(event.value("message").toString()).hasMatch())
        return;
    if (PlaybackSourceRequest::mediaError(event) || event.value("error_code") == "cache" ||
        event.value("event") == "stalled")
        observe(attempt, false);
}

void DomainAffinity::observe(Attempt &attempt, bool success)
{
    if (!attempt.network || attempt.domain.isEmpty())
        return;
    auto &seen = success ? attempt.succeeded : attempt.failed;
    if (std::exchange(seen, true) || m_pending.size() >= 64)
        return;
    if (attempt.network->ready && attempt.network->key.isEmpty())
        return;
    if (prefetch())
        m_pending.append({attempt.network, attempt.domain, success});
}

void DomainAffinity::refreshNetwork()
{
    prefetch();
}

QVariantMap DomainAffinity::currentNetwork() const
{
    return {{"key", m_connected.key}, {"label", m_connected.name}};
}

void DomainAffinity::finishProbe(const PlaybackNetwork::Identity &network)
{
    auto completed = std::exchange(m_current, {});
    if (!completed)
        return;
    const auto &key = network.key;
    const bool connectionChanged = m_connected != network;
    m_connected = network;
    completed->key = key;
    completed->ready = true;
    bool changed = false;
    const auto results = std::exchange(m_pending, {});
    for (const auto &result : results) {
        if (key.isEmpty())
            continue;
        // Output may start before the initial lookup finishes. A separate,
        // later snapshot must confirm that the network still matches.
        if (result.initial == completed)
            m_pending.append(result);
        else if (result.initial->key == key) {
            record(key, result.domain, result.success);
            changed = true;
        }
    }
    if (!m_pending.isEmpty())
        prefetch();
    // Merely opening the dialog must not create a history entry.
    if (!key.isEmpty() && m_scores.contains(key) && m_names.value(key) != network.name) {
        m_names[key] = network.name;
        m_settings.setValue(SettingsKeys::Playback::DomainNetworkNames, m_names);
        changed = true;
    }
    if (changed)
        emit scoresChanged();
    if (connectionChanged)
        emit currentNetworkChanged();
    emit networkReady();
}

void DomainAffinity::cancelPending()
{
    m_pending.clear();
}

void DomainAffinity::record(const QString &key, const QString &domain, bool success)
{
    auto domains = m_scores.value(key).toMap();
    const auto previous = domains.value(domain).toMap();
    const int score = count(previous, "score");
    const int failures = count(previous, "failures");
    const auto increment = [](int n) { return n < std::numeric_limits<int>::max() ? n + 1 : n; };
    domains[domain] =
        QVariantMap{{"score", success ? increment(score) : qMax(0, score - int(failures > 0))},
                    {"failures", success ? 0 : increment(failures)}};
    m_scores[key] = domains;
    m_settings.setValue(SettingsKeys::Playback::DomainScores, m_scores);
}

QVariantList DomainAffinity::networks() const
{
    QVariantList result;
    for (auto it = m_scores.cbegin(); it != m_scores.cend(); ++it) {
        const auto domains = it.value().toMap();
        QVariantList rows;
        for (auto d = domains.cbegin(); d != domains.cend(); ++d) {
            const auto stats = d.value().toMap();
            rows.append(QVariantMap{{"domain", d.key()},
                                    {"score", count(stats, "score")},
                                    {"failures", count(stats, "failures")}});
        }
        // QVariantMap is key ordered. Stable sorting preserves alphabetical ties.
        std::stable_sort(rows.begin(), rows.end(), [](const QVariant &a, const QVariant &b) {
            return a.toMap().value("score").toInt() > b.toMap().value("score").toInt();
        });
        result.append(QVariantMap{{"key", it.key()},
                                  {"label", m_names.value(it.key()).toString()},
                                  {"total", total(domains)},
                                  {"rows", rows}});
    }
    return result;
}

bool DomainAffinity::resetScores()
{
    cancelPending();
    m_settings.remove(SettingsKeys::Playback::DomainScores);
    m_settings.remove(SettingsKeys::Playback::DomainNetworkNames);
    m_settings.sync();
    if (m_settings.status() != SettingsStore::NoError) {
        m_settings.setValue(SettingsKeys::Playback::DomainScores, m_scores);
        m_settings.setValue(SettingsKeys::Playback::DomainNetworkNames, m_names);
        return false;
    }
    m_scores.clear();
    m_names.clear();
    emit scoresChanged();
    return true;
}
} // namespace EchoMusic
