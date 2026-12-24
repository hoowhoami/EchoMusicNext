#include "ThemeStore.h"

namespace EchoMusic
{
namespace
{
const ThemeSettings::Schema &schemaFor(const QString &key)
{
    static const auto schemas = [] {
        QMap<QString, ThemeSettings::Schema> result;
        for (const auto &item : ThemeSettings::builtins())
            result[item.key].expand(item.key);
        return result;
    }();
    static const ThemeSettings::Schema empty;
    const auto it = schemas.constFind(key);
    return it == schemas.cend() ? empty : it.value();
}
} // namespace

void ThemeStore::restoreProfiles(const QJsonObject &object)
{
    const auto saved = object.value("version").toInt() == 4 ? object : QJsonObject();
    const auto mode = saved.value("mode").toInt(System);
    if (mode >= System && mode <= Dark)
        m_mode = Mode(mode);
    const auto key = saved.value("theme").toString();
    if (AppearanceCatalog::isBuiltinTheme(key))
        m_key = key;
    restoreBackgroundDraft(saved.value("draft").toObject());
    if (m_key == "custom" && m_imageId.isEmpty())
        m_key = "echo";
    const auto profiles = saved.value("profiles").toObject();
    for (const auto &theme : ThemeSettings::builtins()) {
        const auto &schema = schemaFor(theme.key);
        auto values = schema.defaults;
        const auto savedValues = profiles.value(theme.key).toObject();
        for (auto i = savedValues.begin(); i != savedValues.end(); ++i) {
            if (!values.contains(i.key()))
                continue;
            auto candidate = values;
            candidate[i.key()] = i.value().toVariant();
            if (schema.validate(candidate).isEmpty())
                values = candidate;
        }
        m_profiles.insert(theme.key, values);
    }
}
QVariantMap ThemeStore::builtinProfileDefaults(const QString &key) const
{
    return schemaFor(key).defaults;
}
QVariantList ThemeStore::builtinSections(const QString &key) const
{
    return schemaFor(key).sections;
}
bool ThemeStore::patchBuiltinProfile(const QString &key, const QVariantMap &patch)
{
    const auto &schema = schemaFor(key);
    if (schema.base.isEmpty())
        return false;
    auto values = builtinProfile(key);
    for (auto i = patch.begin(); i != patch.end(); ++i) {
        if (!schema.defaults.contains(i.key()))
            return false;
        values[i.key()] = i.value();
    }
    if (!schema.validate(values).isEmpty())
        return false;
    if (values == builtinProfile(key))
        return true;
    m_profiles[key] = values;
    save();
    emit profilesChanged();
    if (m_key == key && !catalogThemeActive())
        resolve();
    return true;
}
void ThemeStore::patchActive(const QVariantMap &patch)
{
    if (!catalogThemeActive())
        patchBuiltinProfile(m_key, patch);
}
void ThemeStore::resetBuiltinProfile(const QString &key)
{
    patchBuiltinProfile(key, builtinProfileDefaults(key));
}
bool ThemeStore::selectBuiltinTheme(const QString &key)
{
    if (!AppearanceCatalog::isBuiltinTheme(key))
        return false;
    if (backgroundPreview() || m_importing)
        endBackgroundPreview();
    if (key == "custom" && m_imageId.isEmpty())
        return false;
    m_key = key;
    m_extensions->setBuiltinSelection(key);
    save();
    m_extensions->clearTheme();
    return true;
}
void ThemeStore::setWindowFrostCapability(bool supported, const QString &error)
{
    if (m_supportsFrost == supported && m_windowError == error)
        return;
    m_supportsFrost = supported;
    m_windowError = error;
    // Applying a theme can itself update the backdrop error. Do not re-enter setAppearance.
    emit windowCapabilityChanged();
}

void ThemeStore::resolveControls()
{
    const auto *entry = catalogThemeActive() ? m_extensions->theme() : nullptr;
    const auto profile = entry ? entry->configuration()->values() : builtinProfile(m_key);
    const auto &schema = entry ? entry->schema : schemaFor(m_key);
    const auto hostMode = hostColorMode();
    const auto resolveMode = [&](const QString &value) {
        if (value == "default")
            return entry ? entry->defaultMode : QStringLiteral("system");
        return value.isEmpty() ? hostMode : value;
    };
    QString owner;
    const auto temporary = m_overrides.colorMode(owner);
    QString mode = temporary;
    if (mode.isEmpty() && entry && entry->colorMode != "inherit")
        mode = entry->colorMode;
    if (mode.isEmpty() && schema.defaults.contains("colorMode") &&
        profile.value("colorMode") != "inherit")
        mode = profile.value("colorMode").toString();
    const auto isDark = [&](const QString &value) {
        return value == "dark" || (value == "system" && m_systemDark);
    };
    bool dark = isDark(resolveMode(mode));
    QVariantMap recipe;
    if (entry) {
        const auto resolveVariant = [&](bool variant) {
            return m_extensions->resolveTheme({{"dark", variant},
                                               {"systemDark", m_systemDark},
                                               {"hostMode", hostMode},
                                               {"supportsWindowFrost", m_supportsFrost},
                                               {"coverColor", m_coverColor.name(QColor::HexArgb)}});
        };
        recipe = resolveVariant(dark);
        if (m_extensions->theme() != entry)
            return; // Failure already triggered a new resolution against the fallback.
        const auto requested = recipe.value("colorMode").toString();
        if (temporary.isEmpty() && !requested.isEmpty() && requested != "inherit") {
            mode = requested;
            // Pin the first decision even if the second resolver asks to flip back.
            if (dark != isDark(resolveMode(mode))) {
                dark = !dark;
                recipe = resolveVariant(dark);
                if (m_extensions->theme() != entry)
                    return;
                recipe["colorMode"] = mode;
            }
        }
    } else
        recipe = schema.recipe(profile);
    m_effectiveMode = resolveMode(mode);
    m_modeOwner = mode.isEmpty()     ? QString()
                  : !owner.isEmpty() ? owner
                  : entry            ? entry->title
                                     : m_extensions->builtinTitle(m_key);
    m_dark = dark;
    m_extensionAppearance = m_overrides.resolve(recipe, dark);
    const auto material = m_extensionAppearance.value("material").toMap();
    m_panelOpacity = material.value("panelOpacity", 50).toInt();
    m_backgroundShade =
        !entry && m_key == "custom" ? m_imageShade : material.value("backgroundShade").toInt();
    m_transparency = material.value("transparency").toInt();
    m_windowFrosted = material.value("windowFrosted").toBool();
    m_floatingFrosted = material.value("floatingFrosted").toBool();
    const auto atmosphere = m_extensionAppearance.value("atmosphere").toMap();
    m_coverAtmosphere = atmosphere.value("enabled").toBool();
    m_atmosphereHeight = atmosphere.value("height", 70).toInt();
    m_atmosphereStrength = atmosphere.value("strength", 100).toInt();
    const auto accent = m_extensionAppearance.value("accent").toMap();
    m_coverAccent = accent.value("source") == "cover";
    m_customAccent = accent.value("source") == "custom";
    const auto raw = schema.defaults.contains("customAccent") ? profile.value("customAccent")
                                                              : QVariant("#0071e3");
    m_selectedAccent = QColor(accent.value("color", raw).toString());
}
} // namespace EchoMusic
