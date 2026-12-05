#pragma once
#include "PlaybackTrack.h"
#include <QJsonObject>
#include <QStringList>

namespace EchoMusic
{
class PlaybackService;
/// Playback-owned domain adapter. The facade remains the only Qt state owner;
/// this adapter creates no parallel queue, clock, session or native runtime.
class PlaybackSessionController final
{
public:
    explicit PlaybackSessionController(PlaybackService &owner) : m_playback(owner) {}
    void invalidate(bool preserveLyrics = false, bool preserveMetadata = false);
    void restoreCurrentMetadata();
    void ensureRestoredMetadata();
    bool canReuseRestoredMetadata(const PlaybackTrack &track) const;
    void ensureLyrics();
    void requestLyrics();
    void requestEmbeddedMetadata();
    void shutdown();
    void beginHistory();
    void finishHistory();

private:
    PlaybackService &m_playback;
    bool m_restoredMetadataPending = false;
    QString m_reusableMetadataKey, m_reusableMetadataHash;
};
} // namespace EchoMusic
