#include "SongPresentation.h"
#include "PlaybackTrack.h"
#include "SongMetadataService.h"
#include "SongRowFacts.h"
#include <QJsonArray>
namespace EchoMusic::SongPresentation
{
QJsonObject projection(const QJsonObject &song)
{
    auto result = SongMetadataService::observationInput(song);
    if (song.contains("privilege"))
        result.insert("privilege", song.value("privilege"));
    // Search markup/ranges belong to the source query, never the audio cache.
    if (song.contains("search_presentation"))
        result.insert("search_presentation", song.value("search_presentation"));
    auto metadata = result.value("metadata").toObject();
    const auto original = song.value("metadata").toObject();
    // Recommendation context belongs to this source row, not the shared
    // metadata observation cache for the audio identity.
    for (const auto *key : {"history_key", "recommendation", "listen_count", "played_at",
                            "play_count", "cloud_operation", "artist_listened"})
        if (original.contains(key))
            metadata.insert(key, original.value(key));
    result.insert("metadata", metadata);
    return result;
}
QJsonObject value(const QJsonObject &song)
{
    const auto track = PlaybackTrack::fromDomain(song);
    return {
        {"song", projection(song)},
        {"badges", QJsonArray::fromVariantList(songPrivilegeTags(track))},
        {"quality", songQualityLabel(track)},
        {"quality_tags", QJsonArray::fromVariantList(songQualityTags(track))},
        // Copyright labels do not decide whether authorization can be attempted.
        {"playable", track.catalogPrivilege != 40},
        {"track_playable", track.playable()},
        {"original", track.catalogMetadata.value("originality_code").toInt() > 0},
        {"extra", song.value("metadata").toObject().value("listen_count").isDouble()
                      ? QString::number(
                            song.value("metadata").toObject().value("listen_count").toInteger()) +
                            QObject::tr("次")
                      : QString()}};
}
SongDatasetStore::Row row(const QJsonObject &song, qint64 ordinal, const QString &viewId)
{
    const auto track = PlaybackTrack::fromDomain(song);
    return {viewId.isEmpty() ? track.id : viewId,
            track.title,
            track.artist,
            track.album,
            track.durationMs,
            ordinal,
            song,
            value(song)};
}
SongDatasetStore::CachedRow reference(const QJsonObject &song,
                                      SongDatasetStore::Generation generation,
                                      SongDatasetStore::Reference reference)
{
    const auto track = PlaybackTrack::fromDomain(song);
    SongDatasetStore::Identity identity{
        track.id,         track.hash,
        track.localPath,  SongMetadataService::completionId(song),
        track.songId,     track.catalogPrivilege != 40,
        track.playable(), SongMetadataService::needsCompletion(song)};
    return {std::move(generation), std::move(reference), std::move(identity)};
}
} // namespace EchoMusic::SongPresentation
