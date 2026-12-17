#include "EchoPluginCoverStream.h"
#include "EchoPluginContext.h"
#include "PlaybackService.h"
#include "ThemeStore.h"
#include <QMediaPlayer>
#include <QVideoFrame>

namespace EchoMusic
{
EchoPluginCoverStream::EchoPluginCoverStream(QObject *parent) : QObject(parent) {}
EchoPluginCoverStream::~EchoPluginCoverStream()
{
    for (const auto &connection : std::as_const(m_connections))
        disconnect(connection);
    release();
}
void EchoPluginCoverStream::setView(EchoPluginViewContext *view)
{
    if (view == m_view && (view || m_connections.isEmpty()))
        return;
    for (const auto &connection : std::as_const(m_connections))
        disconnect(connection);
    m_connections.clear();
    release();
    m_view = view;
    if (view && view->m_scope) {
        auto *scope = view->m_scope.data();
        const auto clear = [this] { setView(nullptr); };
        m_connections << connect(view, &QObject::destroyed, this, clear)
                      << connect(view, &EchoPluginViewContext::aboutToClose, this, clear)
                      << connect(scope, &EchoPluginContext::sessionInvalidated, this, clear)
                      << connect(scope, &EchoPluginContext::activeChanged, this,
                                 &EchoPluginCoverStream::reconcile)
                      << connect(&scope->host().theme, &ThemeStore::changed, this,
                                 &EchoPluginCoverStream::reconcile)
                      << connect(&scope->host().playback, &PlaybackService::changed, this,
                                 &EchoPluginCoverStream::reconcile)
                      << connect(scope->host().playback.lyricAppearance(),
                                 &LyricAppearance::changed, this,
                                 &EchoPluginCoverStream::reconcile);
        reconcile();
    }
    emit viewChanged();
}
void EchoPluginCoverStream::reconcile()
{
    if (!m_view || !m_view->active()) {
        release();
        return;
    }
    const auto &host = m_view->m_scope->host();
    if (!host.theme.motionEnabled() || !host.playback.playing() ||
        !host.playback.lyricAppearance()->dynamicAlbumCover()) {
        release();
        return;
    }
    if (m_controller)
        return;
    m_controller = host.playback.dynamicCover();
    connect(m_controller, &DynamicCoverController::changed, this, &EchoPluginCoverStream::refresh);
    m_controller->setSurfaceActive(this, true);
    refresh();
}
void EchoPluginCoverStream::release()
{
    auto *controller = m_controller.data();
    if (controller) {
        disconnect(controller, &DynamicCoverController::changed, this,
                   &EchoPluginCoverStream::refresh);
        m_controller = nullptr;
    }
    stop();
    if (controller)
        controller->setSurfaceActive(this, false);
    if (!m_source.isEmpty()) {
        m_source.clear();
        emit availableChanged();
    }
}
void EchoPluginCoverStream::refresh()
{
    const auto source = m_controller ? m_controller->source() : QUrl();
    if (source == m_source)
        return;
    stop();
    const bool hadSource = available();
    m_source = source;
    if (hadSource != available())
        emit availableChanged();
    play();
}
void EchoPluginCoverStream::setSink(QVideoSink *sink)
{
    if (m_sink == sink)
        return;
    stop();
    m_sink = sink;
    emit sinkChanged();
    play();
}
void EchoPluginCoverStream::stop()
{
    if (m_player) {
        disconnect(m_firstFrame);
        m_player->setVideoSink(nullptr);
        m_player->stop();
        m_player.reset();
    }
    if (m_ready) {
        m_ready = false;
        emit readyChanged();
    }
}
void EchoPluginCoverStream::play()
{
    if (!m_sink || m_player || !available() || !m_controller)
        return;
    m_player = std::make_unique<QMediaPlayer>();
    auto *player = m_player.get();
    player->setLoops(QMediaPlayer::Infinite);
    player->setVideoSink(m_sink);
    // Queue fallback outside the decoder callback. A retired generation
    // cannot skip the new track's first URL, even if it uses the same source.
    connect(
        player, &QMediaPlayer::errorOccurred, this,
        [this, guard = QPointer(player), failed = m_source] {
            if (guard && guard == m_player.get() && m_controller)
                m_controller->nextSource(failed);
        },
        Qt::QueuedConnection);
    m_firstFrame =
        connect(m_sink, &QVideoSink::videoFrameChanged, player, [this](const QVideoFrame &frame) {
            if (!m_ready && frame.isValid()) {
                disconnect(m_firstFrame);
                m_ready = true;
                emit readyChanged();
            }
        });
    player->setSource(m_source);
    player->play();
}
} // namespace EchoMusic
