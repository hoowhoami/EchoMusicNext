#include "EchoPluginAudio.h"
#include "EchoPluginContext.h"
#include "PlaybackService.h"
#include "PlayerSpectrum.h"
#include <QUuid>
#include <QFileInfo>
#include <QDir>
#include <QRegularExpression>
#include <utility>
namespace EchoMusic
{
static QVariantList boxed(QSpan<const double> values)
{
    QVariantList result;
    result.reserve(values.size());
    for (double sample : values)
        result.append(sample);
    return result;
}
EchoPluginSpectrumFrame::EchoPluginSpectrumFrame(EchoPluginContext &scope, QObject *parent)
    : QObject(parent), m_scope(scope)
{
}
void EchoPluginSpectrumFrame::replace(const SpectrumFrameData &frame)
{
    m_data = frame;
    m_legacy.clear();
    emit changed();
}
QVariantList EchoPluginSpectrumFrame::bandMeans() const
{
    return boxed(m_data.bandMeans);
}
QJSValue EchoPluginSpectrumFrame::copy(QSpan<const double> values) const
{
    auto &engine = m_scope.engine();
    const auto constructor = engine.globalObject().property(QStringLiteral("Float64Array"));
    // A null QByteArray leaves Qt's JS ArrayBuffer without backing data.
    // Idle/paused frames still promise independent typed arrays, including
    // when there are no native samples to copy.
    if (values.isEmpty())
        return constructor.callAsConstructor({QJSValue(0)});
    const QByteArray bytes(reinterpret_cast<const char *>(values.data()), values.size_bytes());
    return constructor.callAsConstructor({engine.toScriptValue(bytes)});
}
QJSValue EchoPluginSpectrumFrame::copyBins() const
{
    return copy(m_data.bins);
}
QJSValue EchoPluginSpectrumFrame::copyWaveform() const
{
    return copy(m_data.waveform());
}
QVariant EchoPluginSpectrumFrame::legacy() const
{
    if (m_data.state.isEmpty() || m_legacy.isValid())
        return m_legacy;
    QVariantMap frame{{"state", state()}, {"source", source()}, {"timestamp", timestamp()},
                      {"peak", peak()},   {"rms", rms()},       {"bins", boxed(m_data.bins)}};
    if (state() == QStringLiteral("playing")) {
        frame.insert("timePos", timePos());
        frame.insert("sampleRate", sampleRate());
        frame.insert("fftSize", fftSize());
        frame.insert("minFrequency", minFrequency());
        frame.insert("maxFrequency", maxFrequency());
    }
    if (m_data.includeWaveform)
        frame.insert("waveform", boxed(m_data.waveform()));
    m_legacy = frame;
    return m_legacy;
}
EchoPluginAudio::EchoPluginAudio(EchoPluginContext &scope)
    : QObject(&scope), m_scope(scope), m_spectrum(scope)
{
    m_spectrum.setParent(this);
}
EchoPluginOperation *EchoPluginAudio::installDspEngine(const QString &path, const QString &sha256)
{
    auto *permissions = m_scope.host().permissions;
    if (!permissions || !m_scope.package().capabilities.contains("dspInstall"))
        return m_scope.rejected("CapabilityDenied", "Declare dspInstall capability");
    if (!m_scope.committed())
        return m_scope.rejected("Unavailable", "Install after plugin activation");
    static const QRegularExpression digestPattern(QStringLiteral(R"(\A[0-9a-fA-F]{64}\z)"));
    static const QRegularExpression unsafePath(QStringLiteral(R"([:\p{Cc}\p{Cf}])"));
    if (path.size() > 512 || unsafePath.match(path).hasMatch() || QDir::cleanPath(path) != path ||
        !digestPattern.match(sha256).hasMatch())
        return m_scope.rejected("InvalidArgument", "Expected a package path and SHA-256 digest");
    const auto library = m_scope.package().resolve(path);
    const auto suffix = PluginPackage::currentPlatform() == "windows" ? "dll"
                        : PluginPackage::currentPlatform() == "macos" ? "dylib"
                                                                      : "so";
    if (library.isEmpty() || library != QDir(m_scope.package().root).filePath(path) ||
        QFileInfo(library).suffix().toLower() != suffix)
        return m_scope.rejected("InvalidArgument", "Expected a bundled library for this platform");

    QPointer<EchoPluginOperation> op = m_scope.operation();
    if (op->finished())
        return op;
    op->start();
    const auto digest = sha256.toLower();
    const auto resource = path + ':' + digest;
    const auto revoked = connect(
        permissions, &PluginPermissionStore::revoked, op,
        [op, caller = m_scope.installationId()](const QString &installation, const QString &cap) {
            if (installation == caller && cap == "dspInstall")
                op->cancel();
        });
    connect(op, &EchoPluginOperation::completed, op, [revoked] { disconnect(revoked); });
    permissions->authorize(
        m_scope, "dspInstall",
        tr("只允许可信来源。安装后可在音效面板切换。卸载插件时可选择删除独占的引擎。\nSHA-256：%1")
            .arg(digest),
        op,
        [this, library, digest, op] {
            auto *audio = m_scope.host().playback.audioControls();
            auto *registry = audio->providers();
            // Revocation, account changes and retirement all cancel the scoped operation.
            // Never replace the library behind a running graph.
            const auto permitted = [op, audio, digest](const QString &id) {
                return op && !op->finished() &&
                       (id.isEmpty() || id != audio->providerId() ||
                        audio->providerInfo().value("contentHash").toString() == digest);
            };
            const auto complete = [op](const QVariantMap &record, const QString &error) {
                if (!op || op->finished())
                    return;
                if (!error.isEmpty())
                    op->fail("InstallFailed", error);
                else
                    op->succeed(QVariantMap{{"id", record.value("id")},
                                            {"name", record.value("name")},
                                            {"version", record.value("version")}});
            };
            if (audio->effectPending() ||
                !registry->installBundled(library, digest, m_scope.installationId(), permitted,
                                          complete))
                op->fail("Busy", "Audio engine change already in progress");
        },
        resource);
    return op;
}
EchoPluginSpectrumSubscription::EchoPluginSpectrumSubscription(EchoPluginContext &scope,
                                                               EchoPluginRegistration &lease,
                                                               const QVariantMap &options)
    : QObject(&scope), m_broker(*scope.host().playback.spectrum()), m_lease(lease),
      m_frame(scope, this)
{
    connect(&m_broker, &PlayerSpectrum::frameReady, this,
            [this](quint64 id, const SpectrumFrameData &frame) {
                if (id == m_id && m_lease.active() && !m_paused) {
                    m_frame.replace(frame);
                    emit frameChanged();
                }
            });
    connect(&m_broker, &PlayerSpectrum::statusChanged, this,
            &EchoPluginSpectrumSubscription::statusChanged);
    connect(&m_lease, &EchoPluginRegistration::activeChanged, this,
            &EchoPluginSpectrumSubscription::activeChanged);
    lease.stage(
        [this, options] {
            m_id = m_broker.subscribe(this, options);
            if (m_paused)
                m_broker.setPaused(m_id, true);
            return m_id != 0;
        },
        [this] {
            m_broker.remove(std::exchange(m_id, 0));
            m_frame.replace({});
            emit frameChanged();
        });
}
EchoPluginSpectrumSubscription::~EchoPluginSpectrumSubscription()
{
    m_broker.remove(m_id);
}
QVariant EchoPluginSpectrumSubscription::status() const
{
    return m_broker.status();
}
void EchoPluginSpectrumSubscription::setPaused(bool paused)
{
    if (m_paused == paused)
        return;
    m_paused = paused;
    if (m_id)
        m_broker.setPaused(m_id, paused);
    if (paused) {
        m_frame.replace({});
        emit frameChanged();
    }
    emit pausedChanged();
}
void EchoPluginSpectrumSubscription::dispose()
{
    m_lease.dispose();
}
EchoPluginSpectrum::EchoPluginSpectrum(EchoPluginContext &scope) : QObject(&scope), m_scope(scope)
{
    connect(scope.host().playback.spectrum(), &PlayerSpectrum::statusChanged, this,
            &EchoPluginSpectrum::statusChanged);
}
EchoPluginSpectrumSubscription *EchoPluginSpectrum::subscribe(const QVariantMap &options)
{
    if (!m_scope.package().capabilities.contains("audioSpectrum"))
        return nullptr;
    auto *lease =
        m_scope.registration("spectrum", QUuid::createUuid().toString(QUuid::WithoutBraces));
    if (!lease)
        return nullptr;
    auto *sub = new EchoPluginSpectrumSubscription(m_scope, *lease, options);
    QQmlEngine::setObjectOwnership(sub, QQmlEngine::CppOwnership);
    connect(lease, &EchoPluginRegistration::activeChanged, sub, [sub, lease] {
        if (!lease->active()) {
            sub->deleteLater();
            lease->deleteLater();
        }
    });
    if (m_scope.committed() && !lease->commit())
        lease->dispose();
    return sub;
}
QVariant EchoPluginSpectrum::getStatus() const
{
    return m_scope.host().playback.spectrum()->status();
}
} // namespace EchoMusic
