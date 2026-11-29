#pragma once
#include <QVariantMap>

namespace EchoMusic
{
// Byte limits are caller policy, not a host-wide payload tier. Parsing does
// not allocate buffers; Qt still owns its native transport representation.
struct PluginWebSocketLimits
{
    qint64 messageBytes = 1024 * 1024;
    qint64 bufferedBytes = 4 * 1024 * 1024;

    bool read(const QVariantMap &options, QString &error);
};
} // namespace EchoMusic
