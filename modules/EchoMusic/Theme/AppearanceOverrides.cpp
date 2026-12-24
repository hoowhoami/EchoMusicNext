#include "AppearanceOverrides.h"
#include <algorithm>
#include "ThemeSettings.h"
namespace EchoMusic
{
bool AppearanceOverrides::put(const QString &token, QVariantMap definition, int priority,
                              QVariantMap owner)
{
    if (!m_entries.contains(token) && m_entries.size() >= 128)
        return false;
    m_entries.insert(token, {std::move(definition), std::move(owner), priority, ++m_order});
    emit changed();
    return true;
}
void AppearanceOverrides::remove(const QString &token)
{
    if (m_entries.remove(token))
        emit changed();
}
QList<AppearanceOverrides::Entry> AppearanceOverrides::ordered() const
{
    auto entries = m_entries.values();
    std::sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) {
        return a.priority == b.priority ? a.order < b.order : a.priority < b.priority;
    });
    return entries;
}
QVariantMap AppearanceOverrides::resolve(QVariantMap base, bool dark) const
{
    for (const auto &entry : ordered()) {
        auto patch = entry.definition.value(dark ? "dark" : "light").toMap();
        // Resolve both forms of temporary accent in the same priority order.
        const auto color = patch.value("palette").toMap().value("accent");
        if (color.isValid()) {
            QVariantMap accent{{"source", "theme"}, {"color", color}};
            accent.insert(patch.value("accent").toMap());
            patch["accent"] = accent;
        }
        ThemeSettings::merge(base, patch);
        if (entry.definition.contains("colorMode"))
            ThemeSettings::merge(base, {{"colorMode", entry.definition.value("colorMode")}});
    }
    return base;
}
QString AppearanceOverrides::colorMode(QString &owner) const
{
    QString mode;
    for (const auto &entry : ordered()) {
        const auto value = entry.definition.value("colorMode").toString();
        if (!value.isEmpty() && value != "inherit") {
            mode = value;
            owner = entry.owner.value("pluginName").toString();
        }
    }
    return mode;
}
QVariantList AppearanceOverrides::records() const
{
    QVariantList out;
    for (const auto &entry : ordered()) {
        auto row = entry.owner;
        row["priority"] = entry.priority;
        out.append(row);
    }
    return out;
}
} // namespace EchoMusic
