#pragma once
#include "EchoPluginViewContext.h"
#include <QPointer>
#include <QVideoSink>
#include <memory>

class QMediaPlayer;

namespace EchoMusic
{
class DynamicCoverController;

/// Internal bridge for EchoPluginDynamicCover. A presentation owns its decoder,
/// never a PlaybackService, a signed URL or permission to advance another stream.
class EchoPluginCoverStream : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(EchoMusic::EchoPluginViewContext *view READ view WRITE setView NOTIFY viewChanged)
    Q_PROPERTY(QVideoSink *sink READ sink WRITE setSink NOTIFY sinkChanged)
    Q_PROPERTY(bool available READ available NOTIFY availableChanged)
    Q_PROPERTY(bool ready READ ready NOTIFY readyChanged)
public:
    explicit EchoPluginCoverStream(QObject *parent = nullptr);
    ~EchoPluginCoverStream() override;
    EchoPluginViewContext *view() const
    {
        return m_view;
    }
    QVideoSink *sink() const
    {
        return m_sink;
    }
    bool available() const
    {
        return !m_source.isEmpty();
    }
    bool ready() const
    {
        return m_ready;
    }
    void setView(EchoPluginViewContext *);
    void setSink(QVideoSink *);
signals:
    void viewChanged();
    void sinkChanged();
    void availableChanged();
    void readyChanged();

private:
    friend class PluginCoverStreamTestAccess;
    void reconcile();
    void release();
    void refresh();
    void stop();
    void play();
    QPointer<EchoPluginViewContext> m_view;
    QPointer<DynamicCoverController> m_controller;
    QPointer<QVideoSink> m_sink;
    QList<QMetaObject::Connection> m_connections;
    QMetaObject::Connection m_firstFrame;
    QUrl m_source;
    std::unique_ptr<QMediaPlayer> m_player;
    bool m_ready = false;
};
} // namespace EchoMusic
