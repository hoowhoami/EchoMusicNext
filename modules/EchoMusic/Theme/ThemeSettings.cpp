#include "ThemeSettings.h"
#include <QColor>
#include <QCoreApplication>
#include <QSet>
#include <cmath>

namespace EchoMusic::ThemeSettings
{
const QList<Builtin> &builtins()
{
    static const QStringList window{"transparency", "windowFrost"};
    static const QStringList common =
        QStringList{"colorMode", "accent", "atmosphere", "backgroundShade", "panelOpacity"} +
        window + QStringList{"floatingFrost"};
    static const QList<Builtin> themes{
        {"echo", QCoreApplication::translate("ThemeSettings", "Echo"),
         QCoreApplication::translate("ThemeSettings", "简约清爽，让音乐成为主角。"), common},
        {"solid", QCoreApplication::translate("ThemeSettings", "纯色"),
         QCoreApplication::translate("ThemeSettings", "以精选主题色铺展柔和色盘。"),
         QStringList{"solidColor"} + common},
        {"custom", QCoreApplication::translate("ThemeSettings", "自定义"),
         QCoreApplication::translate("ThemeSettings", "使用本地图片打造专属背景。"),
         window + QStringList{"colorMode", "accent", "panelOpacity", "floatingFrost"}}};
    return themes;
}
const Builtin *builtin(const QString &key)
{
    for (const auto &item : builtins())
        if (item.key == key)
            return &item;
    return nullptr;
}
bool validMode(const QVariant &value)
{
    return value.typeId() == QMetaType::QString &&
           QStringList{"inherit", "default", "system", "light", "dark"}.contains(value.toString());
}
bool validColor(const QVariant &value)
{
    const QColor color(value.toString());
    return value.typeId() == QMetaType::QString && color.isValid() && color.alpha() == 255;
}
bool validNumber(const QVariant &value, double low, double high)
{
    if (!value.metaType().flags().testFlag(QMetaType::IsEnumeration) &&
        (value.typeId() == QMetaType::Int || value.typeId() == QMetaType::Double ||
         value.typeId() == QMetaType::LongLong || value.typeId() == QMetaType::UInt)) {
        const double n = value.toDouble();
        return std::isfinite(n) && n >= low && n <= high;
    }
    return false;
}
namespace
{
struct Section
{
    QString id, key;
    QVariant initial;
    bool range = false;
};
const QList<Section> fields{{"colorMode", "colorMode", "inherit"},
                            {"solidColor", "seedColor", "#6b9bd1"},
                            {"accent", "accentSource", "theme"},
                            {"atmosphere", "coverAtmosphere", false},
                            {"backgroundShade", "backgroundShade", 0, true},
                            {"panelOpacity", "panelOpacity", 50, true},
                            {"transparency", "transparency", 0, true},
                            {"windowFrost", "windowFrosted", false},
                            {"floatingFrost", "floatingFrosted", false}};
bool integer(const QVariant &n, int min, int max)
{
    return validNumber(n, min, max) && n.toInt() == n.toDouble();
}
} // namespace
QString Schema::expand(const QString &preset, const QVariant &requested, const QString &defaultMode,
                       const QString &themeType)
{
    base = preset;
    const auto *theme = builtin(base);
    if (!base.isEmpty() && !theme)
        return "Unknown built-in theme";
    QVariantList list;
    if (requested.isValid()) {
        if (requested.typeId() != QMetaType::QVariantList &&
            requested.typeId() != QMetaType::QStringList)
            return "settingsSections must be an array";
        list = requested.toList();
    } else if (theme) {
        for (const auto &id : theme->sections)
            list.append(id);
    }
    // Theme plugins can position and configure the shared shade. It is independent
    // of optional window effects and never added to playback skins or image drafts.
    if (!themeType.isEmpty()) {
        const auto sectionId = [](const QVariant &value) {
            return value.typeId() == QMetaType::QString ? value.toString()
                                                        : value.toMap().value("id").toString();
        };
        if (std::none_of(list.cbegin(), list.cend(),
                         [&](const auto &item) { return sectionId(item) == "backgroundShade"; })) {
            const auto panel = std::find_if(list.cbegin(), list.cend(), [&](const auto &item) {
                return sectionId(item) == "panelOpacity";
            });
            list.insert(panel - list.cbegin(), QStringLiteral("backgroundShade"));
        }
    }
    QSet<QString> seen;
    for (const auto &value : list) {
        auto spec =
            value.typeId() == QMetaType::QString ? QVariantMap{{"id", value}} : value.toMap();
        const auto id = spec.value("id").toString();
        const auto field =
            std::find_if(fields.cbegin(), fields.cend(), [&](const auto &f) { return f.id == id; });
        if (field == fields.cend() || seen.contains(id))
            return "Unknown or duplicate theme section: " + id;
        seen.insert(id);
        for (const auto &key : spec.keys())
            if (key != "id" && key != "default" &&
                !(field->range && (key == "min" || key == "max")))
                return "Invalid option for " + id + ": " + key;
        if (field->range) {
            const int limit = id == "backgroundShade" ? 85 : 100;
            auto min = spec.value("min", 0), max = spec.value("max", limit);
            if (!integer(min, 0, limit) || !integer(max, min.toInt(), limit))
                return "Invalid limits for " + id;
            spec["min"] = min;
            spec["max"] = max;
        }
        auto initial = field->initial;
        if (id == "backgroundShade" && themeType == "dynamic" && defaultMode == "light")
            initial = 30;
        if (id == "colorMode" && (defaultMode == "light" || defaultMode == "dark"))
            initial = QStringLiteral("default");
        if (id == "accent")
            defaults.insert("customAccent", "#0071e3");
        if (id == "atmosphere") {
            defaults.insert("atmosphereHeight", 70);
            defaults.insert("atmosphereStrength", 100);
        }
        defaults.insert(field->key, spec.value("default", initial));
        sections.append(spec);
    }
    return {};
}
QString Schema::validate(const QVariantMap &values) const
{
    for (auto i = defaults.cbegin(); i != defaults.cend(); ++i) {
        const auto key = i.key();
        const auto v = values.value(key);
        bool ok = false;
        if (key == "colorMode")
            ok = validMode(v);
        else if (key == "seedColor" || key == "customAccent")
            ok = validColor(v);
        else if (key == "accentSource")
            ok = v.typeId() == QMetaType::QString &&
                 QStringList{"theme", "cover", "custom"}.contains(v.toString());
        else if (key == "atmosphereHeight" || key == "atmosphereStrength")
            ok = integer(v, 20, key == "atmosphereHeight" ? 100 : 200);
        else if (key == "transparency" || key == "panelOpacity" || key == "backgroundShade") {
            for (const auto &s : sections) {
                const auto spec = s.toMap();
                if (spec.value("id") == key)
                    ok = integer(v, spec.value("min").toInt(), spec.value("max").toInt());
            }
        } else
            ok = v.typeId() == QMetaType::Bool;
        if (!ok)
            return "Invalid theme setting: " + key;
    }
    return {};
}
QVariantMap Schema::recipe(const QVariantMap &values) const
{
    // Only explicitly managed keys participate. Older plugins may have unrelated namesakes.
    auto managed = defaults;
    for (auto i = managed.begin(); i != managed.end(); ++i)
        i.value() = values.value(i.key(), i.value());
    QVariantMap result, material;
    for (const auto &key :
         {"transparency", "panelOpacity", "backgroundShade", "windowFrosted", "floatingFrosted"})
        if (managed.contains(key))
            material.insert(key, managed.value(key));
    if (!material.isEmpty())
        result["material"] = material;
    if (managed.contains("colorMode"))
        result["colorMode"] = managed.value("colorMode");
    if (managed.contains("seedColor") || base == "solid")
        result["seedColor"] = managed.value("seedColor", "#6b9bd1");
    if (managed.contains("accentSource")) {
        QVariantMap accent{{"source", managed.value("accentSource")}};
        if (accent.value("source") == "custom")
            accent["color"] = managed.value("customAccent");
        result["accent"] = accent;
    }
    if (managed.contains("coverAtmosphere"))
        result["atmosphere"] = QVariantMap{{"enabled", managed.value("coverAtmosphere")},
                                           {"height", managed.value("atmosphereHeight")},
                                           {"strength", managed.value("atmosphereStrength")}};
    return result;
}
void merge(QVariantMap &recipe, const QVariantMap &patch)
{
    for (auto it = patch.cbegin(); it != patch.cend(); ++it) {
        if (it.value().typeId() == QMetaType::QVariantMap) {
            auto fields = recipe.value(it.key()).toMap();
            fields.insert(it.value().toMap());
            recipe[it.key()] = fields;
        } else if (it.key() != "colorMode" || it.value() != "inherit")
            recipe[it.key()] = it.value();
    }
}
} // namespace EchoMusic::ThemeSettings
