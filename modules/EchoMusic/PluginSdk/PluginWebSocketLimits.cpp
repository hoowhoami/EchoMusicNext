#include "PluginWebSocketLimits_p.h"
#include <QWebSocket>
#include <algorithm>
#include <cmath>

namespace EchoMusic
{
bool PluginWebSocketLimits::read(const QVariantMap &options, QString &error)
{
    const auto integer = [&](const QString &key, qint64 fallback, qint64 &out) {
        const auto value = options.value(key, fallback);
        switch (value.metaType().id()) {
        case QMetaType::Int:
        case QMetaType::UInt:
        case QMetaType::LongLong:
        case QMetaType::ULongLong:
        case QMetaType::Double:
        case QMetaType::Float:
            break;
        default:
            error = key + " must be a positive safe integer";
            return false;
        }
        const double bytes = value.toDouble();
        if (!std::isfinite(bytes) || bytes < 1 || bytes > 9007199254740991. ||
            bytes != std::floor(bytes)) {
            error = key + " must be a positive safe integer";
            return false;
        }
        out = qint64(bytes);
        return true;
    };
    if (!integer("maxMessageBytes", 1024 * 1024, messageBytes) ||
        !integer("maxBufferedBytes", std::max(qint64(4 * 1024 * 1024), messageBytes),
                 bufferedBytes))
        return false;
    if (quint64(messageBytes) > QWebSocket::maxIncomingMessageSize()) {
        error = "maxMessageBytes exceeds this Qt transport's supported size";
        return false;
    }
    if (bufferedBytes < messageBytes) {
        error = "maxBufferedBytes must hold at least one message";
        return false;
    }
    return true;
}
} // namespace EchoMusic
