#include "EchoPluginPlayer.h"
#include <QJsonDocument>
#include "EchoPluginContext.h"
#include "PlaybackService.h"
#include "EchoPluginViewContext.h"
#include "EchoPluginPermissions.h"
#include <cmath>
#include <QTimer>
#include <QMetaMethod>
#include <utility>
namespace EchoMusic
{
EchoPluginReadModel::EchoPluginReadModel(QAbstractItemModel &source, QObject *parent)
    : QAbstractListModel(parent), m_source(source)
{
    connect(&source, &QAbstractItemModel::modelAboutToBeReset, this, [this] { beginResetModel(); });
    connect(&source, &QAbstractItemModel::modelReset, this, [this] { endResetModel(); });
    connect(&source, &QAbstractItemModel::rowsAboutToBeInserted, this,
            [this](const QModelIndex &, int first, int last) { beginInsertRows({}, first, last); });
    connect(&source, &QAbstractItemModel::rowsInserted, this, [this] { endInsertRows(); });
    connect(&source, &QAbstractItemModel::rowsAboutToBeRemoved, this,
            [this](const QModelIndex &, int first, int last) { beginRemoveRows({}, first, last); });
    connect(&source, &QAbstractItemModel::rowsRemoved, this, [this] { endRemoveRows(); });
    connect(&source, &QAbstractItemModel::rowsAboutToBeMoved, this,
            [this](const QModelIndex &, int first, int last, const QModelIndex &, int target) {
                beginMoveRows({}, first, last, {}, target);
            });
    connect(&source, &QAbstractItemModel::rowsMoved, this, [this] { endMoveRows(); });
    connect(&source, &QAbstractItemModel::dataChanged, this,
            [this](const QModelIndex &first, const QModelIndex &last, const QList<int> &roles) {
                emit dataChanged(index(first.row()), index(last.row()), roles);
            });
    connect(this, &QAbstractItemModel::modelReset, this, &EchoPluginReadModel::changed);
    connect(this, &QAbstractItemModel::rowsInserted, this, &EchoPluginReadModel::changed);
    connect(this, &QAbstractItemModel::rowsRemoved, this, &EchoPluginReadModel::changed);
    connect(this, &QAbstractItemModel::rowsMoved, this, &EchoPluginReadModel::changed);
    connect(this, &QAbstractItemModel::dataChanged, this, &EchoPluginReadModel::changed);
}
int EchoPluginReadModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_source.rowCount();
}
QVariant EchoPluginReadModel::data(const QModelIndex &item, int role) const
{
    return item.isValid() ? m_source.data(m_source.index(item.row(), 0), role) : QVariant();
}
QHash<int, QByteArray> EchoPluginReadModel::roleNames() const
{
    return m_source.roleNames();
}
EchoPluginLyricModel::EchoPluginLyricModel(EchoPluginContext &scope, QObject *parent)
    : EchoPluginReadModel(*scope.host().playback.lyrics(), parent), m_scope(scope)
{
}
int EchoPluginLyricModel::snapIndexAt(qint64 positionMs, qint64 durationMs) const
{
    return m_scope.active() ? m_scope.host().playback.lyrics()->snapIndexAt(positionMs, durationMs)
                            : -1;
}
qint64 EchoPluginLyricModel::singingStartAt(int row) const
{
    return m_scope.active() ? m_scope.host().playback.lyrics()->singingStartAt(row) : -1;
}
class PlaybackEventChannel final : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;
    bool observed() const
    {
        return isSignalConnected(QMetaMethod::fromSignal(&PlaybackEventChannel::delivered));
    }
signals:
    void delivered(const QVariantMap &value);
};
void EchoPluginPlayer::dispatch(const QString &name, const QVariantMap &value)
{
    auto *channel = m_channels.value(name);
    if (channel && m_scope.active() && channel->observed())
        emit channel->delivered(value.isEmpty() ? snapshot() : value);
}
EchoPluginPlayer::EchoPluginPlayer(EchoPluginContext &scope, PlaybackService &host)
    : QObject(&scope), m_scope(scope), m_host(host), m_audioSource(scope), m_favorites(scope),
      m_queue(*host.queue(), this), m_lyrics(scope, this), m_climax(*host.climax(), this)
{
    connect(&scope, &EchoPluginContext::sessionInvalidated, this, &EchoPluginPlayer::retireOutput);
    connect(&scope, &EchoPluginContext::activeChanged, this, [this] {
        if (!m_scope.active())
            retireOutput();
    });
    if (auto *store = scope.host().permissions)
        connect(store, &PluginPermissionStore::revoked, this,
                [this](const QString &installation, const QString &cap) {
                    if (installation == m_scope.installationId() &&
                        (cap == "remoteOutput" || cap == "remoteDirect" || cap == "process"))
                        retireOutput();
                });
    connect(&m_climax, &EchoPluginReadModel::changed, this, [this] { dispatch("climaxchange"); });
    connect(&host, &PlaybackService::clockChanged, this, [this] {
        if (!m_scope.active())
            return;
        emit clockChanged();
        if (clock().value("displayState") != m_previous.value("displayState"))
            publishStateEvents();
        emit snapshotChanged();
        dispatch("clock");
    });
    connect(&scope, &EchoPluginContext::activeChanged, this,
            &EchoPluginPlayer::invalidateLyricDocument);
    connect(&scope, &EchoPluginContext::activeChanged, this, &EchoPluginPlayer::lyricChanged);
    connect(&scope, &EchoPluginContext::activeChanged, this, &EchoPluginPlayer::clockChanged);
    connect(&scope, &EchoPluginContext::activeChanged, this, &EchoPluginPlayer::abLoopChanged);
    connect(&scope, &EchoPluginContext::activeChanged, this, &EchoPluginPlayer::snapshotChanged);
    m_previous = snapshot();
    publishStateEvents();
    connect(host.personalFm(), &PersonalFmController::changed, this,
            &EchoPluginPlayer::publishStateEvents);
    connect(host.abLoop(), &PlaybackAbLoop::changed, this, &EchoPluginPlayer::publishStateEvents);
    connect(&host, &PlaybackService::changed, this, &EchoPluginPlayer::publishStateEvents);
    connect(host.lyrics(), &LyricModel::changed, this, [this] {
        invalidateLyricDocument();
        emit lyricChanged();
    });
    connect(host.lyrics(), &LyricModel::currentChanged, this, &EchoPluginPlayer::lyricChanged);
    connect(host.lyricAppearance(), &LyricAppearance::changed, this,
            &EchoPluginPlayer::lyricChanged);
    connect(host.lyricText(), &LyricTextController::changed, this, &EchoPluginPlayer::lyricChanged);
    connect(host.lyricSource(), &LyricSourceController::changed, this,
            &EchoPluginPlayer::lyricChanged);
    connect(&host, &PlaybackService::positionChanged, this, [this] {
        dispatch("timeupdate");
        emit snapshotChanged();
    });
    connect(&host, &PlaybackService::playbackEnded, this, [this] { dispatch("ended"); });
    connect(&host, &PlaybackService::seekCompleted, this, [this] { dispatch("seek"); });
    connect(&host, &PlaybackService::positionChanged, this, &EchoPluginPlayer::positionChanged);
}
QString EchoPluginPlayer::title() const
{
    return m_host.title();
}
QString EchoPluginPlayer::artist() const
{
    return m_host.artist();
}
QString EchoPluginPlayer::album() const
{
    return m_host.album();
}
QUrl EchoPluginPlayer::coverUrl() const
{
    return QUrl(m_host.cover());
}
bool EchoPluginPlayer::loading() const
{
    return m_host.loading();
}
bool EchoPluginPlayer::hasTrack() const
{
    return m_host.hasTrack();
}
QString EchoPluginPlayer::errorMessage() const
{
    return m_host.errorMessage();
}
bool EchoPluginPlayer::playing() const
{
    return m_host.playing();
}
qint64 EchoPluginPlayer::positionMs() const
{
    return m_host.positionMs();
}
qint64 EchoPluginPlayer::durationMs() const
{
    return m_host.durationMs();
}
double EchoPluginPlayer::volume() const
{
    return m_host.volume();
}
double EchoPluginPlayer::speed() const
{
    return m_host.speed();
}
EchoPluginOperation *EchoPluginPlayer::command(std::function<void()> invoke)
{
    if (m_scope.isWallpaper())
        return m_scope.rejected("ReadOnly", "Wallpaper playback is read-only");
    return m_scope.execute(std::move(invoke));
}
EchoPluginOperation *EchoPluginPlayer::play()
{
    return command([this] { m_host.play(); });
}
EchoPluginOperation *EchoPluginPlayer::pause()
{
    return command([this] { m_host.pause(); });
}
EchoPluginOperation *EchoPluginPlayer::toggle()
{
    return command([this] { m_host.toggle(); });
}
EchoPluginOperation *EchoPluginPlayer::stop()
{
    return command([this] { m_host.stop(); });
}
EchoPluginOperation *EchoPluginPlayer::previous()
{
    return command([this] { m_host.previous(); });
}
EchoPluginOperation *EchoPluginPlayer::next()
{
    return command([this] { m_host.next(); });
}
EchoPluginOperation *EchoPluginPlayer::seek(qint64 position)
{
    if (m_scope.isWallpaper())
        return m_scope.rejected("ReadOnly", "Wallpaper playback is read-only");
    return m_scope.execute([this, position] { m_host.seek(position); }, true);
}
EchoPluginOperation *EchoPluginPlayer::setVolume(double value)
{
    if (!std::isfinite(value) || value < 0 || value > 150)
        return m_scope.rejected("InvalidArgument", "Volume must be 0..150 percent");
    return command([this, value] { m_host.setVolume(value); });
}
EchoPluginOperation *EchoPluginPlayer::setAbLoop(const QVariantMap &range)
{
    return control("abLoop", range);
}
EchoPluginOperation *EchoPluginPlayer::setSpeed(double value)
{
    if (!std::isfinite(value) || value < 0.1 || value > 5)
        return m_scope.rejected("InvalidArgument", "Speed must be 0.1..5");
    return command([this, value] { m_host.setSpeed(value); });
}
EchoPluginOperation *EchoPluginPlayer::playIndex(int row)
{
    return command([this, row] { m_host.playIndex(row); });
}
EchoPluginOperation *EchoPluginPlayer::remove(int row)
{
    return command([this, row] { m_host.queue()->remove(row); });
}
EchoPluginOperation *EchoPluginPlayer::move(int from, int to)
{
    return command([this, from, to] { m_host.queue()->move(from, to); });
}
EchoPluginOperation *EchoPluginPlayer::clear()
{
    return command([this] { m_host.queue()->clear(); });
}
QVariantMap EchoPluginReadModel::row(int row) const
{
    if (row < 0 || row >= rowCount())
        return {};
    QVariantMap values;
    const auto roles = roleNames();
    for (auto it = roles.begin(); it != roles.end(); ++it)
        values.insert(QString::fromUtf8(it.value()), data(index(row), it.key()));
    return values;
}
QString EchoPluginPlayer::revision() const
{
    return QString::number(m_host.sourceRevision());
}
QVariantMap EchoPluginPlayer::lyricsInfo() const
{
    auto *lyrics = m_host.lyrics();
    auto *text = m_host.lyricText();
    auto result = lyrics->metadata();
    result.insert(
        {{"count", lyrics->rowCount()},
         {"currentIndex", lyrics->currentIndex()},
         {"offsetMs", lyrics->offsetMs()},
         {"scrollable", lyrics->scrollable()},
         {"hasTranslation", lyrics->hasTranslation()},
         {"hasRomanization", lyrics->hasRomanization()},
         {"translation", text->wantTranslation()},
         {"secondaryColor", m_host.lyricAppearance()->secondaryColor()},
         {"secondaryFollowCoverColor", m_host.lyricAppearance()->secondaryFollowCoverColor()},
         {"romanization", text->wantRomanization()},
         {"conversion", text->conversion()},
         {"globalOffsetMs", text->globalOffsetMs()},
         {"trackOffsetMs", text->trackOffsetMs()},
         {"offsetStep", text->offsetStep()},
         {"state", m_host.lyricState()},
         {"errorMessage", !text->errorMessage().isEmpty()  ? text->errorMessage()
                          : m_host.lyricState() == "error" ? m_host.lyricSource()->errorMessage()
                                                           : QString()},
         {"embeddedErrorMessage", m_host.lyricSource()->embeddedError()},
         {"currentLine", lyrics->lineAt(lyrics->currentIndex())}});
    return result;
}
void EchoPluginPlayer::invalidateLyricDocument()
{
    m_lyricLines = {};
}
QJSValue EchoPluginPlayer::createLyricDocument() const
{
    if (!m_scope.active())
        return {};
    QVariantList rows;
    auto *model = m_host.lyrics();
    rows.reserve(model->rowCount());
    for (int i = 0; i < model->rowCount(); ++i)
        rows << model->lineAt(i);
    // Plain JS arrays preserve identity across reads. Qt's QVariant wrappers
    // would otherwise project every nested row/word again on each access.
    auto prepareDocument = m_scope.engine().evaluate(
        QStringLiteral("(function(json){"
                       "var mutations={copyWithin:true,fill:true,pop:true,push:true,reverse:true,"
                       "shift:true,sort:true,splice:true,unshift:true};"
                       "var deny=function(){throw new TypeError('Lyric document is read-only');};"
                       "function readonly(v){if(v===null||typeof v!=='object')return v;"
                       "Object.keys(v).forEach(function(k){v[k]=readonly(v[k]);});"
                       "Object.freeze(v);var array=Array.isArray(v);"
                       "return new Proxy(v,{get:function(t,k,r){"
                       "if(array&&mutations[k]===true)return deny;return Reflect.get(t,k,r);},"
                       "set:deny,defineProperty:deny,deleteProperty:deny,setPrototypeOf:deny});}"
                       "return readonly(JSON.parse(json));})"));
    const auto encoded = QJsonDocument::fromVariant(rows).toJson(QJsonDocument::Compact);
    return prepareDocument.call({QJSValue(QString::fromUtf8(encoded))});
}
QJSValue EchoPluginPlayer::lyricSnapshotWithInfo(const QVariantMap &information) const
{
    if (!m_scope.active())
        return m_scope.engine().newObject();
    // Qt's isArray() does not recognize the read-only Proxy; undefined is
    // the explicit invalidation marker, while JS Array.isArray stays true.
    if (m_lyricLines.isUndefined())
        m_lyricLines = createLyricDocument();
    if (m_lyricLines.isError())
        return m_lyricLines;
    auto result = m_scope.engine().newObject();
    for (auto it = information.cbegin(); it != information.cend(); ++it)
        result.setProperty(it.key(), m_scope.engine().toScriptValue(it.value()));
    result.setProperty("lines", m_lyricLines);
    return result;
}
QJSValue EchoPluginPlayer::lyricSnapshot() const
{
    auto information = lyricsInfo();
    information.insert("revision", revision());
    return lyricSnapshotWithInfo(information);
}
QString EchoPluginPlayer::outputOwner() const
{
    return m_scope.installationId();
}
void EchoPluginPlayer::retireOutput()
{
    if (m_scope.contextId() != "main" || !m_outputRevision)
        return;
    ++m_outputRevision;
    m_host.cast()->withdrawDevices(outputOwner());
}
EchoPluginOperation *EchoPluginPlayer::setRemoteDevices(const QVariantList &devices)
{
    if (!m_scope.active() || !m_scope.committed() || m_scope.contextId() != "main" ||
        !m_scope.package().capabilities.contains("remoteOutput"))
        return m_scope.rejected("CapabilityDenied",
                                "Remote output requires an active main provider");
    const auto revision = ++m_outputRevision;
    if (devices.isEmpty()) {
        m_host.cast()->withdrawDevices(outputOwner());
        auto *op = m_scope.operation();
        if (!op->finished()) {
            op->start();
            op->succeed(true);
        }
        return op;
    }
    if (devices.size() > 32 ||
        QJsonDocument::fromVariant(devices).toJson(QJsonDocument::Compact).size() > 65536)
        return m_scope.rejected("LimitExceeded", "Remote device list is too large");
    for (const auto &row : devices)
        if (row.toMap().value("direct").toBool() &&
            (!m_scope.package().capabilities.contains("remoteDirect") ||
             !m_scope.permissions()->granted("remoteDirect")))
            return m_scope.rejected("CapabilityDenied",
                                    "Direct links require separate authorization");
    return m_scope.permissions()->authorize(
        "remoteOutput", tr("投放时共享当前音频的临时访问地址，允许设备回报进度、音量和曲终。"),
        [this, devices, revision](EchoPluginOperation *op) {
            if (revision != m_outputRevision || !m_scope.active()) {
                op->cancel();
                return;
            }
            const auto send = [self = QPointer(this),
                               epoch = m_scope.accountEpoch()](const QVariantMap &command) {
                if (!self)
                    return;
                QMetaObject::invokeMethod(
                    self,
                    [self, epoch, command] {
                        if (self && self->m_scope.active() &&
                            epoch == self->m_scope.accountEpoch() &&
                            (command.value("action") == "disconnect" ||
                             (self->m_scope.permissions()->granted("remoteOutput") &&
                              self->m_host.cast()->acceptsCommand(self->outputOwner(), command))))
                            emit self->remoteCommand(command);
                    },
                    Qt::QueuedConnection);
            };
            auto rows = devices;
            for (auto &value : rows) {
                auto row = value.toMap();
                if (row.value("sourceLabel").toString().trimmed().isEmpty()) {
                    row.insert("sourceLabel", m_scope.package().name);
                    value = row;
                }
            }
            if (!m_host.cast()->publishDevices(outputOwner(), rows, send))
                op->fail("InvalidArgument", "Invalid remote output or device limit reached");
            else
                op->succeed(true);
        });
}
bool EchoPluginPlayer::reportRemoteEvent(const QVariantMap &event)
{
    return m_scope.active() && m_scope.contextId() == "main" && m_outputRevision &&
           m_scope.permissions()->granted("remoteOutput") &&
           m_host.cast()->reportOutput(outputOwner(), event);
}
EchoPluginOperation *EchoPluginPlayer::readMedia(const QVariantMap &options)
{
    if (!m_scope.package().capabilities.contains("mediaRead"))
        return m_scope.rejected("CapabilityDenied", "Declare mediaRead capability");
    for (auto it = options.cbegin(); it != options.cend(); ++it)
        if (it.key() != "maxBytes" && it.key() != "timeoutMs" && it.key() != "revision")
            return m_scope.rejected("InvalidArgument", "Unknown media read option: " + it.key());
    const auto positiveInteger = [&options](const QString &key, double fallback, double maximum) {
        bool ok = true;
        const auto n = options.contains(key) ? options.value(key).toDouble(&ok) : fallback;
        return ok && std::isfinite(n) && n >= 1 && n <= maximum && std::floor(n) == n ? qint64(n)
                                                                                      : qint64(0);
    };
    const auto limit = positiveInteger("maxBytes", 32 * 1024 * 1024, 9007199254740991.0);
    const auto timeout = positiveInteger("timeoutMs", 30000, 24 * 60 * 60 * 1000);
    const auto expectedRevision = options.value("revision", revision()).toString();
    if (!limit || !timeout ||
        (options.contains("revision") &&
         options.value("revision").metaType().id() != QMetaType::QString))
        return m_scope.rejected("InvalidArgument", "Invalid media read options");
    if (expectedRevision != revision())
        return m_scope.rejected("StaleTrack", "Playback track changed");
    const auto source = m_host.currentMediaUrl();
    if (source.isEmpty())
        return m_scope.rejected("Unavailable", "Current media is not resolved");
    if (m_host.live() || !QStringList{"file", "http", "https"}.contains(source.scheme()) ||
        source.path().endsWith(".m3u8", Qt::CaseInsensitive) ||
        source.path().endsWith(".m3u", Qt::CaseInsensitive) ||
        source.path().endsWith(".mpd", Qt::CaseInsensitive))
        return m_scope.rejected("UnsupportedMedia", "Current source is not a finite audio file");
    const QVariantMap metadata{{"revision", expectedRevision},
                               {"track", snapshot().value("track")}};
    auto *op = m_scope.permissions()->authorize(
        "mediaRead", tr("读取当前音频，用于插件处理或向外部服务传输"),
        [this, source, expectedRevision, limit, timeout, metadata](EchoPluginOperation *operation) {
            if (expectedRevision != revision() || source != m_host.currentMediaUrl()) {
                operation->fail("StaleTrack", "Playback source changed");
                return;
            }
            m_scope.net()->readMedia(operation, source, limit, timeout, metadata);
        });
    // Authorization can finish synchronously, before we can observe completed().
    if (op->finished())
        return op;
    const auto changed =
        connect(&m_host, &PlaybackService::changed, op, [this, op, source, expectedRevision] {
            if (!op->finished() && (expectedRevision != revision() ||
                                    source != m_host.currentMediaUrl() || m_host.live()))
                op->cancel();
        });
    connect(op, &EchoPluginOperation::completed, op, [changed] { QObject::disconnect(changed); });
    if (auto *permissions = m_scope.host().permissions) {
        const auto revoked =
            connect(permissions, &PluginPermissionStore::revoked, op,
                    [op, installation = m_scope.installationId()](
                        const QString &revokedInstallation, const QString &capability) {
                        if (revokedInstallation == installation && capability == "mediaRead")
                            op->cancel();
                    });
        connect(op, &EchoPluginOperation::completed, op,
                [revoked] { QObject::disconnect(revoked); });
    }
    return op;
}
QVariantMap EchoPluginPlayer::clock() const
{
    return m_scope.active() ? m_host.clock() : QVariantMap();
}
double EchoPluginPlayer::samplePosition() const
{
    return m_scope.active() ? m_host.clockPosition() : 0;
}
QVariantMap EchoPluginPlayer::currentTrack() const
{
    const auto &track = m_host.currentTrack();
    return QVariantMap{
        {"id", track.id},
        {"hash", track.hash},
        {"sourceId", track.catalogMetadata.value("plugin_source").toString()},
        {"data", track.catalogMetadata.value("plugin_data").toObject().toVariantMap()},
        {"title", track.title},
        {"artist", track.artist},
        {"artistLinks", track.artistLinks()},
        {"album", track.album},
        {"albumId", QString::number(track.albumId)},
        {"songId", QString::number(track.songId)},
        {"cover", track.cover},
        {"durationMs", QVariant::fromValue(track.durationMs)}};
}
QColor EchoPluginPlayer::coverColor() const
{
    return m_host.coverColor();
}
int EchoPluginPlayer::playMode() const
{
    return int(m_host.playMode());
}
bool EchoPluginPlayer::personalFm() const
{
    return m_host.personalFm()->active();
}
bool EchoPluginPlayer::favorite() const
{
    return m_host.libraryActions() && m_host.libraryActions()->favorite();
}
bool EchoPluginPlayer::favoriteBusy() const
{
    return m_host.libraryActions() &&
           (m_host.libraryActions()->favoriteLoading() || m_host.libraryActions()->favoriteBusy());
}
QVariantMap EchoPluginPlayer::abLoop() const
{
    return m_scope.active() ? m_host.abLoop()->snapshot() : QVariantMap();
}
QVariantMap EchoPluginPlayer::snapshot() const
{
    const auto timing = clock();
    return {
        {"clock", timing},
        {"displayState", timing.value("displayState")},
        {"busyReason", timing.value("busyReason")},
        {"revision", revision()},
        {"track", currentTrack()},
        {"title", title()},
        {"artist", artist()},
        {"album", album()},
        {"cover", coverUrl()},
        {"coverColor", coverColor()},
        {"playing", playing()},
        {"loading", loading()},
        {"hasTrack", hasTrack()},
        {"positionMs", positionMs()},
        {"durationMs", durationMs()},
        {"timelineKind", m_host.timelineKind()},
        {"live", m_host.live()},
        {"seekable", m_host.seekable()},
        {"volume", volume()},
        {"speed", speed()},
        {"abLoop", abLoop()},
        {"playMode", playMode()},
        {"quality", m_host.quality()},
        {"effectiveQuality", m_host.effectiveQuality()},
        {"resolvedQuality", m_host.resolvedQuality()},
        {"effect", m_host.songEffect()},
        {"appliedEffect", m_host.appliedSongEffect()},
        {"sourceKind", m_host.sourceKind()},
        {"sourceNotice", m_host.sourceNotice()},
        {"sourceNoticeCode", m_host.sourceNoticeCode()},
        {"favorite", favorite()},
        {"favoriteBusy", favoriteBusy()},
        {"favoriteLoading", m_host.libraryActions() && m_host.libraryActions()->favoriteLoading()},
        {"favoriteAvailable",
         m_host.libraryActions() && m_host.libraryActions()->favoriteAvailable()},
        {"favoriteKnown", m_host.libraryActions() && m_host.libraryActions()->favoriteKnown()},
        {"favoriteError",
         m_host.libraryActions() ? m_host.libraryActions()->favoriteError() : QString()},
        {"personalFm", personalFm()},
        {"fm", QVariantMap{{"signedIn", m_host.personalFm()->signedIn()},
                           {"busy", m_host.personalFm()->busy()},
                           {"mode", m_host.personalFm()->mode()},
                           {"songPool", m_host.personalFm()->songPool()},
                           {"current", m_host.personalFm()->current()},
                           {"sideTracks", m_host.personalFm()->sideTracks()},
                           {"currentPlaying", m_host.personalFm()->currentPlaying()},
                           {"errorMessage", m_host.personalFm()->errorMessage()}}},
        {"errorMessage", errorMessage()},
        {"lyrics", lyricsInfo()}};
}
void EchoPluginPlayer::publishStateEvents()
{
    const auto state = snapshot();
    if (m_library != m_host.libraryActions()) {
        disconnect(m_libraryConnection);
        m_library = m_host.libraryActions();
        if (m_library)
            m_libraryConnection = connect(m_host.libraryActions(), &PlaybackLibraryActions::changed,
                                          this, &EchoPluginPlayer::publishStateEvents);
    }
    // Publish the baseline before callbacks: an observer may invalidate the
    // provider synchronously and cause another state notification.
    const auto previous = std::exchange(m_previous, state);
    const auto differs = [&](const QString &field) {
        return state.value(field) != previous.value(field);
    };
    if (differs("revision") || differs("track"))
        emit currentTrackChanged();
    if (differs("revision"))
        emit revisionChanged();
    if (differs("title"))
        emit titleChanged();
    if (differs("artist"))
        emit artistChanged();
    if (differs("album"))
        emit albumChanged();
    if (differs("cover"))
        emit coverUrlChanged();
    if (differs("loading"))
        emit loadingChanged();
    if (differs("hasTrack"))
        emit hasTrackChanged();
    if (differs("errorMessage"))
        emit errorMessageChanged();
    if (differs("playing"))
        emit playingChanged();
    if (differs("durationMs"))
        emit durationMsChanged();
    if (differs("volume"))
        emit volumeChanged();
    if (differs("abLoop"))
        emit abLoopChanged();
    if (differs("speed"))
        emit speedChanged();
    if (differs("coverColor"))
        emit coverColorChanged();
    if (differs("playMode"))
        emit playModeChanged();
    if (differs("personalFm"))
        emit personalFmChanged();
    if (differs("favorite"))
        emit favoriteChanged();
    if (differs("favoriteBusy"))
        emit favoriteBusyChanged();
    if (state != previous)
        emit snapshotChanged();
    bool favoriteStateChanged = false;
    for (const auto &field : {"favorite", "favoriteAvailable", "favoriteKnown", "favoriteLoading",
                              "favoriteBusy", "favoriteError"})
        favoriteStateChanged |= state.value(field) != previous.value(field);
    if (differs("abLoop"))
        dispatch("abloopchange", state);
    if (favoriteStateChanged)
        dispatch("favoritechange", state);
    if (state.value("revision") != previous.value("revision"))
        dispatch("trackchange", state);
    if (state.value("playing") != previous.value("playing"))
        dispatch(playing() ? "play" : "pause", state);
    if (state.value("loading") != previous.value("loading") ||
        state.value("playing") != previous.value("playing") ||
        state.value("displayState") != previous.value("displayState"))
        dispatch("statechange", state);
    if (!errorMessage().isEmpty() && state.value("errorMessage") != previous.value("errorMessage"))
        dispatch("error", state);
}
EchoPluginOperation *EchoPluginPlayer::control(const QString &action, const QVariantMap &args)
{
    auto *view = new EchoPluginViewContext(m_scope, "main", nullptr);
    auto *op = view->command(action, args);
    if (op) {
        connect(op, &EchoPluginOperation::completed, view, [this, view, op] {
            op->setParent(&m_scope);
            view->deleteLater();
        });
        if (op->finished()) {
            op->setParent(&m_scope);
            view->deleteLater();
        }
    } else
        view->deleteLater();
    return op;
}
EchoPluginRegistration *EchoPluginPlayer::on(const QString &id, const QString &event,
                                             const QJSValue &callback, bool immediate)
{
    if (!callback.isCallable() ||
        !QStringList{"trackchange", "statechange", "play", "pause", "ended", "seek", "error",
                     "timeupdate", "clock", "favoritechange", "climaxchange", "abloopchange"}
             .contains(event))
        return nullptr;
    auto *lease = m_scope.registration("playbackEvent", id);
    if (!lease)
        return nullptr;
    auto connection = std::make_shared<QMetaObject::Connection>();
    const auto deliver = [this, lease, callback](const QVariantMap &value) {
        if (lease->active() && m_scope.active())
            m_scope.call(callback, {m_scope.engine().toScriptValue(value)});
    };
    lease->stage(
        [this, lease, event, deliver, immediate, connection] {
            auto *&channel = m_channels[event];
            if (!channel)
                channel = new PlaybackEventChannel(this);
            *connection = connect(channel, &PlaybackEventChannel::delivered, lease, deliver);
            if (immediate && (event != "play" || playing()))
                QTimer::singleShot(0, lease, [this, deliver] { deliver(snapshot()); });
            return true;
        },
        [connection] { QObject::disconnect(*connection); });
    if (m_scope.committed() && !lease->commit())
        lease->dispose();
    return lease;
}
} // namespace EchoMusic
#include "EchoPluginPlayer.moc"
