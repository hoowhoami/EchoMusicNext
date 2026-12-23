#pragma once
#include <QString>

namespace EchoMusic::PlaybackNetwork
{
struct Identity
{
    QString key;
    QString name;
    bool operator==(const Identity &) const = default;
};

/// Worker only. Keep adapter identifiers inside the probe.
Identity current();
Identity wifi(const QString &mac, const QString &ssid);
QString wifiKey(QString mac, const QString &ssid);
#ifdef Q_OS_MACOS
/// Only the settings UI may initiate a system authorization prompt.
QString permission();
void requestPermission();
#endif
} // namespace EchoMusic::PlaybackNetwork
