#pragma once
#include "SpectrumFrame.h"
#include <QObject>
#include <QThread>
#include <QTimer>
#include <QJsonObject>
#include <memory>
#include <optional>
#include <QStringList>
namespace EchoMusic
{
struct AudioSink;
struct AudioLaneState
{
    double volume, durationSeconds;
    quint64 underruns;
    qsizetype bufferedFrames;
    bool ended, failed, paused;
};
/// GUI-facing engine bridge. The worker alone owns the Rust handle. Callback
/// context survives drain; high-rate observations coalesce in a bounded mailbox.
class AudioEngine final : public QObject
{
    Q_OBJECT
public:
    enum Command
    {
        Play,
        Pause,
        Stop,
        Seek,
        Volume,
        Speed,
        LoopFile,
        OutputGainDb // Local PCM only, 0 to +6 dB. Matches EchoAudioCommand.
    };
    explicit AudioEngine(QObject *parent = nullptr, const QJsonObject &options = {});
    void stallTimeout(double seconds);
    void networkTimeout(double seconds);
    void userAgent(const QString &value);
    ~AudioEngine() override;
    void load(const QString &source, quint64 sequence, qint64 audioTrack = 0);
    /// Two or three already resolved sources. Slot zero owns all transport events.
    void loadLanes(const QStringList &sources, quint64 sequence, const QList<int> &tracks = {});
    void attachStems(const QByteArray &stems, quint64 sequence, quint64 revision, double balance);
    void cancelStems(quint64 sequence, bool release);
    void replaceLane(int slot, const QString &source);
    /// Gain targets are process-wide atomics, independent of the worker-owned handle.
    bool setStemBalance(double position);
    bool setLaneVolume(int slot, double volume);
    double laneVolume(int slot) const;
    std::optional<AudioLaneState> laneState(int slot) const;
    void switchSource(const QString &source, quint64 sequence, qint64 audioTrack = 0,
                      quint64 sourceRevision = 0);
    void cancelSourceReplacement();
    /// Retire old audio while retaining the output device during URL resolution.
    void beginSourceChange();
    void beginNext(quint64 revision);
    void prepareNext(const QString &source, qint64 trackId, quint64 sequence, quint64 requestId,
                     quint64 revision, double normalizationGainDb, const QByteArray &stems = {});
    void clearNext();
    void commitNext(quint64 revision);
    void adoptSequence(quint64 sequence);
    void transition(int mode, double fadeSeconds, bool matchTempo);
    void command(Command command, double value = 0);
    void playFaded(double volume, int durationMs);
    void pauseFaded(int durationMs, quint64 requestId);
    void equalizer(const QList<double> &gains);
    void output(const QString &name, bool exclusive, quint64 revision = 0);
    void refreshDevices();
    void configureSpectrum(const QJsonObject &options);
    void spectrumSnapshot(quint64 revision, quint64 request);
    void disconnectPolicy(bool pause);
    void effect(const QJsonObject &configuration, quint64 revision = 0);
    void normalization(double gainDb);
    void mediaMetadata(const QString &title, const QString &artist, const QString &album,
                       qint64 durationMs, const QByteArray &cover = {}, bool live = false,
                       bool seekable = true);
    void mediaTimeline(qint64 positionMs, qint64 durationMs, bool playing, double rate);
    void retryInitialization(const QJsonObject &options);
    void shutdown();
signals:
    void eventReceived(const QJsonObject &event);
    void spectrumReceived(quint64 track, quint64 revision, quint64 request,
                          QSharedPointer<const RawSpectrumFrame> frame);
    void closed();

private:
    QThread m_thread;
    QObject *m_worker;
    QTimer m_drain;
    std::shared_ptr<AudioSink> m_sink;
    bool m_closing = false, m_restartPending = false;
};
} // namespace EchoMusic
