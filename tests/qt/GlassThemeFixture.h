#pragma once

#include "AppearanceCatalog.h"
#include <QTemporaryDir>

namespace EchoMusic::Test
{
// Independent of the author repository. PluginRuntimeTest exercises the
// packaged plugin, while UI tests supply the same normalized material.
inline const auto glassThemeKey = QStringLiteral("fixture:theme:crystal");
inline bool registerGlassTheme(AppearanceCatalog *catalog, const QTemporaryDir &directory)
{
    auto *entry = new AppearanceEntry(catalog);
    entry->key = glassThemeKey;
    entry->installation = "fixture";
    entry->token = "fixture-crystal";
    entry->title = "Crystal";
    entry->kind = "theme";
    const QVariantMap variant{{"material", QVariantMap{{"style", "liquidGlass"}}}};
    entry->definition = {{"light", variant}, {"dark", variant}};
    entry->config = new AppearanceConfiguration(directory.filePath("crystal.json"), {}, {}, entry);
    return catalog->insert(entry);
}
} // namespace EchoMusic::Test
