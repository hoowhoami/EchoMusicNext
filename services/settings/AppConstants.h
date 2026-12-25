#pragma once

#include <QString>
#include <QUrl>

namespace EchoMusic::AppConstants
{
// Names relative to Qt's application data and cache roots. Changing a persistent
// name requires a migration for existing installations.
namespace Paths
{
inline constexpr QLatin1StringView plugins{"plugins"};
inline constexpr QLatin1StringView logs{"logs"};
inline constexpr QLatin1StringView musicDatabase{"music.sqlite"};
inline constexpr QLatin1StringView playbackDatabase{"playback.sqlite"};
inline constexpr QLatin1StringView restoreJournal{"settings-restore.json"};
inline constexpr QLatin1StringView updates{"updates"};

inline QString pluginRoot(const QString &applicationData)
{
    return applicationData + '/' + plugins;
}
} // namespace Paths

// Project addresses compiled into the client. Repositories use GitHub owner/name.
inline constexpr QLatin1StringView marketplaceStatsBase{
    "https://echomusic-plugin-marketplace.echomusic.ccwu.cc"};
inline constexpr QLatin1StringView appRepo{"hoowhoami/EchoMusicNext"};
inline constexpr QLatin1StringView pluginRepo{"hoowhoami/EchoMusicNextPlugins"};
inline constexpr QLatin1StringView shareBase{"https://hoowhoami.github.io/EchoMusicNext/share/"};

static_assert(!marketplaceStatsBase.endsWith('/'));
static_assert(shareBase.endsWith('/'));

// Receive previously issued EchoMusic links only at their original location.
inline constexpr QLatin1StringView legacyShareBase{"https://hoowhoami.github.io/EchoMusic/share/"};

inline QString appRepository()
{
    return QStringLiteral("https://github.com/") + appRepo;
}

inline QUrl releasesApi()
{
    return QUrl(QStringLiteral("https://api.github.com/repos/") + appRepo +
                "/releases?per_page=100");
}

inline const QString officialPluginSource = QStringLiteral("https://github.com/") + pluginRepo;
} // namespace EchoMusic::AppConstants
