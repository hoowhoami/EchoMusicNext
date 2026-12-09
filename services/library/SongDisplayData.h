#pragma once
#include <QJsonObject>
#include <QSharedData>
#include <QVariantList>
#include <memory>
#include <tuple>

namespace EchoMusic
{
/// Pure row values. Committed rows contain only their display projection;
/// full resource/provider facts stay in the immutable SQL payload.
struct SongDisplayData : QSharedData
{
    QJsonObject domainSong;
    QString title, artist, album, cover, extra;
    QString titleSort, artistSort, albumSort;
    QVariantList badges;
    QString quality;
    QVariantList qualityTags;
    quint64 albumId = 0, durationMs = 0;
    bool original = false;
    bool operator==(const SongDisplayData &other) const
    {
        return std::tie(domainSong, title, artist, album, cover, extra, titleSort, artistSort,
                        albumSort, badges, quality, qualityTags, albumId, durationMs, original) ==
               std::tie(other.domainSong, other.title, other.artist, other.album, other.cover,
                        other.extra, other.titleSort, other.artistSort, other.albumSort,
                        other.badges, other.quality, other.qualityTags, other.albumId,
                        other.durationMs, other.original);
    }
};
using SongDisplayPtr = QExplicitlySharedDataPointer<SongDisplayData>;
/// Published/updated only on the GUI owner thread. A worker constructs the initial
/// value before publication. Row borrowers share a cell; the source indexes it weakly.
struct SongDisplayCell
{
    SongDisplayPtr value;
};
} // namespace EchoMusic
