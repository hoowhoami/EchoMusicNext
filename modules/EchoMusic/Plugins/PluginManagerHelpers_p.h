#pragma once
#include "SettingsKeys.h"
#include "PluginManager.h"
#include "SharingCommands.h"
#include "NetworkPreferences.h"
#include "PluginPackage.h"
#include "PluginMarketplaceStats.h"
#include <QClipboard>
#include <QDesktopServices>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QSaveFile>
#include <QRegularExpression>
#include <QUrlQuery>
#include <QFutureWatcher>
#include <QtConcurrent>
#include <QDateTime>
#include <QCryptographicHash>

namespace EchoMusic::PluginManagerDetail
{
inline QString localPluginId(const QString &directory)
{
    return PluginPackage::inspectDirectory(directory).id;
}
inline void applyPackageCompatibility(QVariantMap &record, const PluginPackage &package)
{
    // Only the validated manifest supplies release notes, never a cached display field.
    record.remove("changelog");
    record["compatible"] = package.error.isEmpty();
    record["error"] = package.error;
    record["platforms"] = package.platforms;
    // The install manifest names only this host's archive. The publication
    // retains the author's complete set of validated targets, including on cache reads.
    const auto targets = record.value("targetArtifacts").toMap();
    record["platformLabel"] =
        targets.isEmpty() ? package.platformLabel() : PluginPackage::platformLabel(targets.keys());
    record["architectureIncompatible"] = package.architectureIncompatible();
    record["versionIncompatible"] = package.versionIncompatible;
    record["platformIncompatible"] = package.platformIncompatible;
}
inline QString raw(const QVariantMap &source, const QString &path)
{
    return "https://raw.githubusercontent.com/" + source.value("repository").toString() + "/HEAD/" +
           path;
}
inline QUrl freshGithubContentUrl(const QUrl &url)
{
    if (url.host().compare("raw.githubusercontent.com", Qt::CaseInsensitive) != 0)
        return url;
    const auto parts = url.path(QUrl::FullyEncoded).split('/', Qt::SkipEmptyParts);
    if (parts.size() < 4)
        return url;
    // GitHub resolves a moving ref and redirects to its immutable commit URL.
    // A query nonce on raw.githubusercontent.com can still hit the same CDN entry.
    auto fresh = QUrl::fromEncoded(
        ("https://github.com/" + parts[0] + '/' + parts[1] + "/raw/" + parts.mid(2).join('/'))
            .toUtf8());
    fresh.setQuery(url.query());
    return fresh;
}
inline bool sameMarketplacePublisher(const QVariantMap &installed, const QVariantMap &entry)
{
    const auto origin = installed.value("origin").toMap();
    return origin.value("kind") == "marketplace" &&
           !origin.value("repository").toString().isEmpty() &&
           origin.value("repository")
                   .toString()
                   .compare(entry.value("repository").toString(), Qt::CaseInsensitive) == 0;
}
// A same-version repair is a manual install, never a batch update, downgrade
// or implicit replacement of a local installation or another publisher.
inline bool availableReinstall(const QVariantMap &installed, const QVariantMap &entry)
{
    return installed.value("needsReinstall").toBool() && entry.value("compatible").toBool() &&
           sameMarketplacePublisher(installed, entry) &&
           installed.value("version") == entry.value("version");
}
inline bool availableUpdate(const QVariantMap &installed, const QVariantMap &entry)
{
    return !installed.isEmpty() && entry.value("compatible").toBool() &&
           sameMarketplacePublisher(installed, entry) &&
           QVersionNumber::fromString(entry.value("version").toString()) >
               QVersionNumber::fromString(installed.value("version").toString());
}
} // namespace EchoMusic::PluginManagerDetail
