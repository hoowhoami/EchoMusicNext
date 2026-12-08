#include "SharingExtensions.h"
#include <QJsonDocument>
#include <QTimer>
#include <algorithm>
#include <memory>
#include <utility>

namespace EchoMusic
{
QVariantMap shareTargetValue(const ShareTarget &target)
{
    QVariantMap query;
    for (auto i = target.query.cbegin(); i != target.query.cend(); ++i)
        query.insert(i.key(), i.value());
    return {{"type", shareResourceName(target.type)}, {"id", target.id}, {"query", query}};
}
std::optional<ShareTarget> shareTargetFromValue(const QVariant &value)
{
    if (value.metaType().id() != QMetaType::QVariantMap)
        return {};
    const auto map = value.toMap();
    if (map.size() > 3 || map.value("type").metaType().id() != QMetaType::QString ||
        map.value("id").metaType().id() != QMetaType::QString)
        return {};
    for (auto i = map.cbegin(); i != map.cend(); ++i)
        if (!QStringList{"type", "id", "query"}.contains(i.key()))
            return {};
    if (map.contains("query") && map.value("query").metaType().id() != QMetaType::QVariantMap)
        return {};
    ShareTarget target{ShareResource::Song, map.value("id").toString(), {}};
    bool found = false;
    for (auto type : {ShareResource::Song, ShareResource::Playlist, ShareResource::Artist,
                      ShareResource::Album, ShareResource::Plugin, ShareResource::ListenTogether})
        if (shareResourceName(type) == map.value("type").toString()) {
            target.type = type;
            found = true;
        }
    const auto query = map.value("query").toMap();
    if (!found || query.size() > 32)
        return {};
    for (auto i = query.cbegin(); i != query.cend(); ++i) {
        if (i.key().isEmpty() || i.key().size() > 128 ||
            i.value().metaType().id() != QMetaType::QString || i.value().toString().size() > 4096)
            return {};
        target.query.insert(i.key(), i.value().toString());
    }
    if (!validShareTarget(target) || shareAppUrl(target).isEmpty())
        return {};
    return target;
}
struct SharingExtensions::Run
{
    bool resolver = false, finished = false;
    QVariantMap arguments;
    QList<Provider> providers;
    qsizetype index = 0;
    QPointer<QObject> job;
    Reply reply;
};
SharingExtensions::SharingExtensions(QObject *parent) : QObject(parent) {}
SharingExtensions::~SharingExtensions()
{
    blockSignals(true);
    reset();
}
bool SharingExtensions::add(Provider provider)
{
    if (m_providers.size() >= 128 || provider.key.isEmpty() || !provider.invoke || !provider.valid)
        return false;
    for (const auto &entry : std::as_const(m_providers))
        if (entry.key == provider.key)
            return false;
    m_providers.append(std::move(provider));
    std::sort(m_providers.begin(), m_providers.end(), [](const auto &a, const auto &b) {
        return a.priority != b.priority ? a.priority > b.priority : a.key < b.key;
    });
    emit changed();
    return true;
}
void SharingExtensions::remove(const QString &key, const QString &revision)
{
    if (m_providers.removeIf([&](const auto &p) { return p.key == key && p.revision == revision; }))
        emit changed();
}
bool SharingExtensions::hasHandlers() const
{
    return std::any_of(m_providers.cbegin(), m_providers.cend(),
                       [](const auto &p) { return !p.resolver && p.valid(); });
}
bool SharingExtensions::invoking(const QString &prefix) const
{
    for (auto i = m_invoking.cbegin(); i != m_invoking.cend(); ++i)
        if (i.key().startsWith(prefix) && i.value() > 0)
            return true;
    return false;
}
QObject *SharingExtensions::resolve(const QString &text, const QString &source, QObject *lifetime,
                                    Reply reply)
{
    return start(true, {{"text", text}, {"source", source}}, lifetime, std::move(reply));
}
QObject *SharingExtensions::handle(const QVariantMap &payload, QObject *lifetime, Reply reply)
{
    return start(false, payload, lifetime, std::move(reply));
}
QObject *SharingExtensions::start(bool resolver, const QVariantMap &arguments, QObject *lifetime,
                                  Reply reply)
{
    m_jobs.removeIf([](auto job) { return !job; });
    if (!lifetime || m_jobs.size() >= 32)
        return nullptr;
    auto run = std::make_shared<Run>();
    run->resolver = resolver;
    run->arguments = arguments;
    run->reply = std::move(reply);
    run->job = new QObject(lifetime);
    m_jobs.append(run->job);
    for (const auto &p : std::as_const(m_providers))
        if (p.resolver == resolver &&
            (resolver || p.types.isEmpty() ||
             p.types.contains(arguments.value("target").toMap().value("type").toString())))
            run->providers.append(p);
    const QPointer<SharingExtensions> self(this);
    QTimer::singleShot(0, run->job, [self, run] {
        if (!self)
            return;
        if (run->resolver) {
            const auto text = run->arguments.value("text").toString();
            if (text.size() > 65536) {
                self->finish(run, {{}, "LimitExceeded"});
                return;
            }
            if (const auto target = parseShareTarget(text)) {
                self->finish(run, {shareTargetValue(*target), {}});
                return;
            }
        }
        self->next(run);
    });
    return run->job;
}
void SharingExtensions::next(const std::shared_ptr<Run> &run)
{
    if (!run->job || run->finished)
        return;
    while (run->index < run->providers.size()) {
        const auto p = run->providers[run->index++];
        if (!p.valid())
            continue;
        auto *attempt = new QObject(run->job);
        ++m_invoking[p.key];
        connect(attempt, &QObject::destroyed, this, [this, key = p.key] {
            if (--m_invoking[key] <= 0)
                m_invoking.remove(key);
        });
        const QPointer<QObject> guard(attempt);
        const QPointer<SharingExtensions> self(this);
        auto settled = std::make_shared<bool>(false);
        const auto accept = [self, run, p, guard, settled](Result result) {
            if (!self || !run->job || !guard || run->finished || std::exchange(*settled, true))
                return;
            // Retire this attempt before trying another provider. Its request
            // context owns transports; no previous Promise may publish later.
            delete guard.data();
            if (result.errorCode == "Canceled") {
                self->finish(run, {{}, "Canceled"});
                return;
            }
            if (result.errorCode.isEmpty() && p.valid()) {
                if (run->resolver) {
                    if (const auto target = shareTargetFromValue(result.value)) {
                        self->finish(run, {shareTargetValue(*target), {}});
                        return;
                    }
                } else if (result.value.metaType().id() == QMetaType::Bool &&
                           result.value.toBool()) {
                    self->finish(run, {true, {}});
                    return;
                }
            }
            QTimer::singleShot(0, run->job, [self, run] {
                if (self)
                    self->next(run);
            });
        };
        QTimer::singleShot(15000, attempt, [accept] { accept({{}, "Timeout"}); });
        p.invoke(run->arguments, attempt, accept);
        return;
    }
    finish(run, {run->resolver ? QVariant() : QVariant(false), {}});
}
void SharingExtensions::finish(const std::shared_ptr<Run> &run, Result result)
{
    if (!run->job || std::exchange(run->finished, true))
        return;
    const auto job = run->job;
    run->reply(std::move(result));
    if (job)
        job->deleteLater();
}
void SharingExtensions::reset()
{
    const auto jobs = std::exchange(m_jobs, {});
    for (auto job : jobs)
        delete job.data();
}
} // namespace EchoMusic
