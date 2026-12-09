#pragma once
#include <QQuickItem>
#include <QObject>
#include <QSet>
#include <functional>
#include <utility>

namespace EchoMusic::Test
{
/// Counts actual named instances, including pooled items and objects destroyed
/// before the next frame. Use only for lifecycle diagnostics, not frame timings.
class DelegateInstances final : public QObject
{
public:
    explicit DelegateInstances(std::function<bool(const QString &)> matches)
        : m_matches(std::move(matches))
    {
    }
    void watch(QQuickItem *item)
    {
        if (!item || m_seen.contains(item))
            return;
        m_seen.insert(item);
        connect(item, &QObject::objectNameChanged, this,
                [this, item](const QString &name) { record(item, name); });
        connect(item, &QQuickItem::childrenChanged, this, [this, item] {
            for (auto *child : item->childItems())
                watch(child);
        });
        connect(item, &QObject::destroyed, this, [this, item] {
            m_seen.remove(item);
            m_live.remove(item);
        });
        record(item, item->objectName());
        for (auto *child : item->childItems())
            watch(child);
    }
    int created() const
    {
        return m_created;
    }
    int peakLive() const
    {
        return m_peak;
    }
    int live() const
    {
        return m_live.size();
    }

private:
    void record(QObject *object, const QString &name)
    {
        if (!m_matches(name) || m_live.contains(object))
            return;
        m_live.insert(object);
        ++m_created;
        m_peak = qMax(m_peak, int(m_live.size()));
    }
    std::function<bool(const QString &)> m_matches;
    QSet<QObject *> m_seen, m_live;
    int m_created = 0, m_peak = 0;
};
} // namespace EchoMusic::Test
