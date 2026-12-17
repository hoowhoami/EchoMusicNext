#pragma once
#include "PlaybackService.h"
namespace EchoMusic
{
class PlaybackServiceTestAccess
{
public:
    // Adopt a presentation without opening an audio device or real stream.
    static void favoriteTrack(PlaybackService &playback, const PlaybackTrack &track)
    {
        playback.m_track = track;
        emit playback.changed();
    }
    static void playing(PlaybackService &playback, bool value)
    {
        playback.m_playing = value;
        emit playback.changed();
    }
    static void mediaSource(PlaybackService &playback, const QUrl &url)
    {
        playback.m_track = {};
        playback.m_track.id = "media-test";
        playback.m_track.title = "Captured title";
        playback.m_track.catalogMetadata["plugin_source"] = "test.runtime/media";
        playback.m_urls = {url.toString()};
        playback.m_urlIndex = 1;
        playback.m_loading = false;
        ++playback.m_sourceRevision;
        emit playback.changed();
    }
};
} // namespace EchoMusic
