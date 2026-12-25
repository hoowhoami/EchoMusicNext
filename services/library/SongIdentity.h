#pragma once
#include <QJsonObject>

namespace EchoMusic
{
/// Playback snapshots may use an opaque row id alongside an explicit MixSongID.
/// Keep decimal strings exact, including values outside JavaScript's integer range.
inline quint64 songVersionId(const QJsonObject &song)
{
    const auto value = song.value("song_id");
    const auto explicitId = value.isString() ? value.toString().toULongLong()
                                             : quint64(qMax<qint64>(0, value.toInteger()));
    if (explicitId)
        return explicitId;
    const auto cloud = song.value("metadata").toObject().value("cloud_source").toObject();
    if (!cloud.isEmpty())
        return quint64(qMax<qint64>(0, cloud.value("song_id").toInteger()));
    return song.value("id").toString().toULongLong();
}
} // namespace EchoMusic
