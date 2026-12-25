#pragma once
#include "EchoPluginOperation.h"
#include "EchoPluginRegistration.h"
#include "EchoPluginAudioSource.h"
#include "EchoPluginFavorites.h"
#include <QJSValue>
#include <QPointer>
#include <QAbstractListModel>
#include <QVariantMap>
#include <QUrl>
#include <QColor>
namespace EchoMusic
{
class EchoPluginContext;
class PlaybackEventChannel;
class PlaybackService;
/// Read-only projections forward incremental model notifications; plugin code
/// cannot invoke mutation slots on the host's queue/lyric/climax models.
class EchoPluginReadModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by EchoPluginPlayer")
    Q_PROPERTY(int count READ rowCount NOTIFY changed)
public:
    EchoPluginReadModel(QAbstractItemModel &source, QObject *parent);
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    Q_INVOKABLE QVariantMap row(int index) const;

signals:
    void changed();

private:
    QAbstractItemModel &m_source;
};
/// Shares the host progress bar's onset index. Callers choose when to apply
/// the preference (e.g. pointer gestures but not keyboard input).
class EchoPluginLyricModel final : public EchoPluginReadModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by EchoPluginPlayer")
public:
    EchoPluginLyricModel(EchoPluginContext &scope, QObject *parent);
    Q_INVOKABLE int snapIndexAt(qint64 positionMs, qint64 durationMs) const;
    Q_INVOKABLE qint64 singingStartAt(int row) const;

private:
    EchoPluginContext &m_scope;
};
class EchoPluginPlayer final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by EchoPluginContext")
    Q_PROPERTY(EchoMusic::EchoPluginAudioSource *audioSource READ audioSource CONSTANT)
    Q_PROPERTY(EchoMusic::EchoPluginFavorites *favorites READ favorites CONSTANT)
    Q_PROPERTY(QVariantMap currentTrack READ currentTrack NOTIFY currentTrackChanged)
    Q_PROPERTY(QVariantMap snapshot READ snapshot NOTIFY snapshotChanged)
    Q_PROPERTY(QVariantMap clock READ clock NOTIFY clockChanged)
    Q_PROPERTY(QVariantMap lyricsInfo READ lyricsInfo NOTIFY lyricChanged)
    Q_PROPERTY(QString revision READ revision NOTIFY revisionChanged)
    Q_PROPERTY(QString title READ title NOTIFY titleChanged)
    Q_PROPERTY(QString artist READ artist NOTIFY artistChanged)
    Q_PROPERTY(QString album READ album NOTIFY albumChanged)
    Q_PROPERTY(QColor coverColor READ coverColor NOTIFY coverColorChanged)
    Q_PROPERTY(int playMode READ playMode NOTIFY playModeChanged)
    Q_PROPERTY(bool personalFm READ personalFm NOTIFY personalFmChanged)
    Q_PROPERTY(bool favorite READ favorite NOTIFY favoriteChanged)
    Q_PROPERTY(bool favoriteBusy READ favoriteBusy NOTIFY favoriteBusyChanged)
    Q_PROPERTY(QUrl coverUrl READ coverUrl NOTIFY coverUrlChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(bool hasTrack READ hasTrack NOTIFY hasTrackChanged)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY errorMessageChanged)
    Q_PROPERTY(bool playing READ playing NOTIFY playingChanged)
    Q_PROPERTY(qint64 positionMs READ positionMs NOTIFY positionChanged)
    Q_PROPERTY(qint64 durationMs READ durationMs NOTIFY durationMsChanged)
    Q_PROPERTY(double volume READ volume NOTIFY volumeChanged)
    Q_PROPERTY(QVariantMap abLoop READ abLoop NOTIFY abLoopChanged)
    Q_PROPERTY(double speed READ speed NOTIFY speedChanged)
    Q_PROPERTY(EchoMusic::EchoPluginReadModel *queue READ queue CONSTANT)
    Q_PROPERTY(EchoMusic::EchoPluginLyricModel *lyrics READ lyrics CONSTANT)
    Q_PROPERTY(EchoMusic::EchoPluginReadModel *climax READ climax CONSTANT)
public:
    EchoPluginPlayer(EchoPluginContext &scope, PlaybackService &host);
    EchoPluginAudioSource *audioSource()
    {
        return &m_audioSource;
    }
    EchoPluginFavorites *favorites()
    {
        return &m_favorites;
    }
    QVariantMap currentTrack() const;
    QVariantMap snapshot() const;
    QVariantMap clock() const;
    Q_INVOKABLE double samplePosition() const;
    QVariantMap lyricsInfo() const;
    QString revision() const;
    Q_INVOKABLE QJSValue lyricSnapshot() const;
    Q_INVOKABLE EchoMusic::EchoPluginOperation *readMedia(const QVariantMap &options = {});
    /// Script-facing snapshots share immutable rows in this context's engine.
    QJSValue lyricSnapshotWithInfo(const QVariantMap &information) const;
    /// Subscription leases own their JS document independently of legacy reads.
    QJSValue createLyricDocument() const;
    Q_INVOKABLE EchoMusic::EchoPluginOperation *control(const QString &action,
                                                        const QVariantMap &arguments = {});
    Q_INVOKABLE EchoMusic::EchoPluginRegistration *
    on(const QString &id, const QString &event, const QJSValue &callback, bool immediate = false);
    QString title() const;
    QString artist() const;
    QString album() const;
    QColor coverColor() const;
    int playMode() const;
    bool personalFm() const;
    bool favorite() const;
    bool favoriteBusy() const;
    QUrl coverUrl() const;
    bool loading() const;
    bool hasTrack() const;
    QString errorMessage() const;
    bool playing() const;
    qint64 positionMs() const;
    qint64 durationMs() const;
    double volume() const;
    QVariantMap abLoop() const;
    double speed() const;
    EchoPluginReadModel *queue()
    {
        return &m_queue;
    }
    EchoPluginLyricModel *lyrics()
    {
        return &m_lyrics;
    }
    /// Normalized start/end fractions from the same model as PlaybackProgress.
    EchoPluginReadModel *climax()
    {
        return &m_climax;
    }
    Q_INVOKABLE EchoMusic::EchoPluginOperation *setRemoteDevices(const QVariantList &devices);
    Q_INVOKABLE bool reportRemoteEvent(const QVariantMap &event);
    Q_INVOKABLE EchoMusic::EchoPluginOperation *play();
    Q_INVOKABLE EchoMusic::EchoPluginOperation *pause();
    Q_INVOKABLE EchoMusic::EchoPluginOperation *toggle();
    Q_INVOKABLE EchoMusic::EchoPluginOperation *stop();
    Q_INVOKABLE EchoMusic::EchoPluginOperation *previous();
    Q_INVOKABLE EchoMusic::EchoPluginOperation *next();
    Q_INVOKABLE EchoMusic::EchoPluginOperation *seek(qint64 positionMs);
    Q_INVOKABLE EchoMusic::EchoPluginOperation *setVolume(double volume);
    Q_INVOKABLE EchoMusic::EchoPluginOperation *setAbLoop(const QVariantMap &range);
    Q_INVOKABLE EchoMusic::EchoPluginOperation *setSpeed(double speed);
    Q_INVOKABLE EchoMusic::EchoPluginOperation *playIndex(int row);
    Q_INVOKABLE EchoMusic::EchoPluginOperation *remove(int row);
    Q_INVOKABLE EchoMusic::EchoPluginOperation *move(int from, int to);
    Q_INVOKABLE EchoMusic::EchoPluginOperation *clear();
signals:
    void remoteCommand(const QVariantMap &command);
    void lyricChanged();
    void coverColorChanged();
    void playModeChanged();
    void personalFmChanged();
    void favoriteChanged();
    void favoriteBusyChanged();
    void positionChanged();
    void clockChanged();
    void snapshotChanged();
    void currentTrackChanged();
    void revisionChanged();
    void titleChanged();
    void artistChanged();
    void albumChanged();
    void coverUrlChanged();
    void loadingChanged();
    void hasTrackChanged();
    void errorMessageChanged();
    void playingChanged();
    void durationMsChanged();
    void volumeChanged();
    void abLoopChanged();
    void speedChanged();

private:
    EchoPluginOperation *command(std::function<void()> invoke);
    void publishStateEvents();
    void dispatch(const QString &name, const QVariantMap &value = {});
    QHash<QString, PlaybackEventChannel *> m_channels;
    void invalidateLyricDocument();
    mutable QJSValue m_lyricLines;
    QVariantMap m_previous;
    QPointer<QObject> m_library;
    QMetaObject::Connection m_libraryConnection;
    EchoPluginContext &m_scope;
    QString outputOwner() const;
    void retireOutput();
    quint64 m_outputRevision = 0;
    PlaybackService &m_host;
    EchoPluginAudioSource m_audioSource;
    EchoPluginFavorites m_favorites;
    EchoPluginReadModel m_queue;
    EchoPluginLyricModel m_lyrics;
    EchoPluginReadModel m_climax;
};
} // namespace EchoMusic
