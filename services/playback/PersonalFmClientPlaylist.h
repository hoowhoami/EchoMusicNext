#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <optional>

namespace EchoMusic::PersonalFmClientPlaylist
{
constexpr int CollectLimit = 600, HistoryLimit = 500, GarbageLimit = 100;
constexpr int PlaylistLimit = 50, PlaylistTrackLimit = 1000, TotalTrackLimit = 6000;
/// Compact facts only. Input rows are the existing typed catalog response, never wire DTOs.
QJsonObject collectFact(const QJsonObject &entry);
quint32 historySource(const QString &queueKey);
/// Source protocol A/T/C/f/h/m/s. Runs on the repository worker for persistent snapshots.
QJsonArray build(const QJsonArray &playlists, const QJsonArray &history, const QJsonArray &garbage,
                 qint64 now, const std::optional<QJsonArray> &likedTracks = std::nullopt);
} // namespace EchoMusic::PersonalFmClientPlaylist
