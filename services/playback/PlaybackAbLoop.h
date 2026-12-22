#pragma once
#include <QTimer>
#include <QVariantMap>

namespace EchoMusic
{
class PlaybackService;

/// One range per current selection. -1 means unset, zero is a valid timestamp.
class PlaybackAbLoop final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool available READ available NOTIFY changed)
    Q_PROPERTY(bool enabled READ enabled NOTIFY changed)
    Q_PROPERTY(qint64 startMs READ startMs NOTIFY changed)
    Q_PROPERTY(qint64 endMs READ endMs NOTIFY changed)
public:
    explicit PlaybackAbLoop(PlaybackService &player);
    bool available() const
    {
        return m_available;
    }
    bool enabled() const
    {
        return m_enabled;
    }
    qint64 startMs() const
    {
        return m_start;
    }
    qint64 endMs() const
    {
        return m_end;
    }
    QVariantMap snapshot() const;
    Q_INVOKABLE bool configure(qint64 startMs, qint64 endMs, bool enabled);
    Q_INVOKABLE void mark(bool end);
    void reset();
    void refresh();
    void schedule();
    bool restartAtEnd();
signals:
    void changed();

private:
    void apply(qint64 start, qint64 end, bool enabled);
    PlaybackService &m_player;
    QTimer m_deadline;
    qint64 m_start = -1, m_end = -1;
    bool m_enabled = false, m_available = false;
};
} // namespace EchoMusic
