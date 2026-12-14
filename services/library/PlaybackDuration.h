#pragma once
#include <QString>
namespace EchoMusic
{
inline QString playbackDuration(quint64 seconds)
{
    const auto minutes = seconds / 60;
    auto text = QStringLiteral("%1:%2")
                    .arg(minutes % 60, minutes >= 60 ? 2 : 1, 10, QLatin1Char('0'))
                    .arg(seconds % 60, 2, 10, QLatin1Char('0'));
    return minutes >= 60 ? QString::number(minutes / 60) + ":" + text : text;
}
} // namespace EchoMusic
