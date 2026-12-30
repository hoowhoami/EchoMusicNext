#include <cmath>
#include "PluginPackage.h"
#include "PluginFileCapture_p.h"
#include "echo_ffi.h"
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QObject>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QUuid>
#include "PluginPaths.h"
#include <QTemporaryDir>
#include <QVersionNumber>
#include <QSet>
#include <QSysInfo>
#include <algorithm>

namespace EchoMusic
{
PluginPackageDetail::FileCapture PluginPackageDetail::captureFile(QIODevice &file, qint64 remaining)
{
    const auto size = file.size();
    if (file.isSequential() || size < 0)
        return {{}, QStringLiteral("Cannot determine package file size during capture")};
    if (size > remaining)
        return {{}, QStringLiteral("Package exceeds the 128 MiB total capture byte limit")};
    QByteArray data(qsizetype(size), Qt::Uninitialized);
    qint64 received = 0;
    while (received < size) {
        const auto count = file.read(data.data() + received, size - received);
        if (count < 0)
            return {{}, QStringLiteral("Cannot read package file during capture")};
        if (count == 0)
            return {{}, QStringLiteral("Package file was truncated during capture")};
        received += count;
    }
    char extra;
    const auto trailing = file.read(&extra, 1);
    if (trailing < 0)
        return {{}, QStringLiteral("Cannot read package file during capture")};
    if (trailing > 0)
        return {{}, QStringLiteral("Package file changed during capture: file grew")};
    return {std::move(data), {}};
}
namespace
{
// The runtime image is identified by the same ordered byte stream as before.
// Keep only small control files in memory; ordinary assets are hashed/copied
// through one reusable buffer, including when checking an existing image.
QString captureDirectory(const QString &root, const QStringList &files, const QByteArray &manifest,
                         const QString &output, QString &digest)
{
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QByteArray buffer(64 * 1024, Qt::Uninitialized);
    qint64 capturedBytes = 0;
    static const QRegularExpression nativePlugin("(?m)^\\s*(optional\\s+)?plugin\\s+");
    for (const auto &relative : files) {
        QFile source(root + '/' + relative);
        const QFileInfo sourceInfo(source);
        if (sourceInfo.isSymLink() || sourceInfo.isJunction())
            return "Package symlinks are not supported: " + relative;
        // Our reusable chunk is the read buffer. QFile's additional per-file
        // buffering would churn another allocation for every small asset.
        if (!source.open(QIODevice::ReadOnly | QIODevice::Unbuffered))
            return "Cannot read package file: " + relative;
        const auto size = source.size();
        if (size < 0 || size > 128ll * 1024 * 1024 - capturedBytes)
            return "Package exceeds the 128 MiB total capture byte limit";
        if (relative == "manifest.json" && size != manifest.size())
            return "Manifest changed during capture; retry import";
        QFile target;
        if (!output.isEmpty()) {
            target.setFileName(output + '/' + relative);
            if (!QDir().mkpath(QFileInfo(target).absolutePath()) ||
                !target.open(QIODevice::WriteOnly))
                return "Cannot write installed package: " + relative;
        }
        const auto append = [&](QByteArrayView bytes) {
            hash.addData(bytes);
            qsizetype written = 0;
            while (target.isOpen() && written < bytes.size()) {
                const auto count = target.write(bytes.data() + written, bytes.size() - written);
                if (count <= 0)
                    return false;
                written += count;
            }
            return true;
        };
        hash.addData(relative.toUtf8());
        hash.addData(QByteArrayView("\0", 1));
        hash.addData(QByteArray::number(size));
        hash.addData(QByteArrayView("\0", 1));
        if (relative == "manifest.json" || QFileInfo(relative).fileName() == "qmldir") {
            const auto capture =
                PluginPackageDetail::captureFile(source, 128ll * 1024 * 1024 - capturedBytes);
            if (!capture.error.isEmpty())
                return capture.error + ": " + relative;
            if (capture.bytes.size() != size)
                return "Package file changed during capture: " + relative;
            if (relative == "manifest.json" && capture.bytes != manifest)
                return "Manifest changed during capture; retry import";
            if (relative != "manifest.json" &&
                nativePlugin.match(QString::fromUtf8(capture.bytes)).hasMatch())
                return "UI packages cannot load native QML plugins";
            if (!append(capture.bytes))
                return "Cannot write installed package: " + relative;
        } else {
            qint64 received = 0;
            while (received < size) {
                const auto count =
                    source.read(buffer.data(), std::min<qint64>(buffer.size(), size - received));
                if (count < 0)
                    return "Cannot read package file during capture: " + relative;
                if (count == 0)
                    return "Package file was truncated during capture: " + relative;
                if (!append(QByteArrayView(buffer.constData(), count)))
                    return "Cannot write installed package: " + relative;
                received += count;
            }
            char extra;
            const auto trailing = source.read(&extra, 1);
            if (trailing < 0)
                return "Cannot read package file during capture: " + relative;
            if (trailing > 0)
                return "Package file changed during capture: file grew: " + relative;
        }
        capturedBytes += size;
        const auto executable =
            sourceInfo.permissions() & (QFile::ExeOwner | QFile::ExeGroup | QFile::ExeOther);
        if (executable)
            hash.addData(QByteArrayLiteral("\0executable"));
        if (target.isOpen()) {
            if (!target.flush())
                return "Cannot flush installed package: " + relative;
            target.close();
            if (!target.setPermissions(QFile::ReadOwner | QFile::ReadGroup | QFile::ReadOther |
                                       executable))
                return "Cannot set installed package permissions: " + relative;
        }
    }
    digest = QString::fromLatin1(hash.result().toHex());
    return {};
}
} // namespace

QString PluginPackage::extractArchive(const QString &archive, const QString &destination)
{
    if (!QDir().mkpath(destination))
        return QObject::tr("无法创建插件解压目录");
    char error[1024]{};
    if (!echo_plugin_extract_zip(archive.toUtf8().constData(), destination.toUtf8().constData(),
                                 reinterpret_cast<uint8_t *>(error), sizeof(error)))
        return QString::fromUtf8(error);
    return {};
}
QVersionNumber PluginPackage::hostVersion()
{
    // Plugin ranges use the same numeric release core as native application
    // metadata; VERSION remains the sole application version source.
    return QVersionNumber::fromString(QStringLiteral(ECHO_HOST_VERSION));
}
QVersionNumber PluginPackage::sdkVersion()
{
    return {1, 0, 0};
}
QString PluginPackage::currentPlatform()
{
#if defined(Q_OS_WIN)
    return QStringLiteral("windows");
#elif defined(Q_OS_MACOS)
    return QStringLiteral("macos");
#elif defined(Q_OS_LINUX)
    return QStringLiteral("linux");
#else
    return QStringLiteral("unknown");
#endif
}
QString PluginPackage::currentTarget()
{
    // A translated process (e.g. Rosetta) needs the build architecture.
    const auto cpu = QSysInfo::buildCpuArchitecture();
    if (currentPlatform() == "unknown")
        return {};
    if (cpu == "x86_64")
        return currentPlatform() + "-x64";
    if (cpu == "arm64" || cpu == "aarch64")
        return currentPlatform() + "-arm64";
    return {};
}
bool PluginPackage::isTarget(const QString &platform)
{
    static const QRegularExpression target(R"(\A(windows|macos|linux)-(x64|arm64)\z)");
    return target.match(platform).hasMatch();
}
static QString platformName(const QString &value)
{
    const auto os = value.section('-', 0, 0);
    const auto label = os == "windows" ? QStringLiteral("Windows")
                       : os == "macos" ? QStringLiteral("macOS")
                       : os == "linux" ? QStringLiteral("Linux")
                                       : os;
    if (!value.contains('-'))
        return label;
    return label + (value.endsWith("-arm64") ? " ARM64" : " x64");
}
bool PluginPackage::architectureIncompatible() const
{
    if (!platformIncompatible)
        return false;
    const auto prefix = currentPlatform() + '-';
    return std::any_of(platforms.cbegin(), platforms.cend(),
                       [&prefix](const QString &p) { return p.startsWith(prefix); });
}
QString PluginPackage::platformLabel() const
{
    return platformLabel(platforms);
}
QString PluginPackage::platformLabel(const QStringList &platforms)
{
    QStringList names;
    for (const auto &os :
         {QStringLiteral("windows"), QStringLiteral("macos"), QStringLiteral("linux")}) {
        const bool x64 = platforms.contains(os + "-x64");
        const bool arm = platforms.contains(os + "-arm64");
        if (platforms.contains(os) || (x64 && arm))
            names.append(platformName(os));
        else if (x64 || arm)
            names.append(platformName(os + (arm ? "-arm64" : "-x64")));
    }
    if (platforms.size() == 6 || (platforms.size() == 3 && !isTarget(platforms.first())))
        return {};
    return names.join(QStringLiteral("、"));
}
PluginPackage PluginPackage::inspectDirectory(const QString &directory)
{
    QFile file(QDir(directory).filePath("manifest.json"));
    if (!file.open(QIODevice::ReadOnly) || file.size() > 256 * 1024) {
        PluginPackage result;
        result.error = QObject::tr("缺少插件清单或清单过大");
        return result;
    }
    return inspectManifest(file.readAll());
}
QStringList PluginPackage::supportedFeatures()
{
    QStringList features{"graphics.floatTexture",
                         "graphics.floatTexture.base64",
                         "graphics.shaderComposition",
                         "graphics.blendEquations",
                         "graphics.depthMsaa",
                         "graphics.pipelineState",
                         "graphics.limits",
                         "manifest.platforms",
                         "playback.clock",
                         "appearance.overrides",
                         "app.icons",
                         "app.autoStarted",
                         "files.audioMetadata",
                         "graphics.rhi",
                         "graphics.resources",
                         "graphics.submissions",
                         "graphics.mrt",
                         "graphics.indirect",
                         "graphics.textureViews",
                         "graphics.textureArrays",
                         "graphics.textureDimensions",
                         "graphics.sharedResources",
                         "graphics.vertexStreams",
                         "graphics.textureSources",
                         "graphics.backdropTexture",
                         "graphics.liquidGlass",
                         "text.glyphs",
                         "graphics.glyphRun.canvas",
                         "graphics.glyphAtlases",
                         "graphics.compute",
                         "graphics.readback",
                         "ui.navigation",
                         "settings.host",
                         "settings.lyricControls",
                         "settings.lyricSpacing",
                         "settings.lyricTypography",
                         "settings.lyricStyle",
                         "settings.network",
                         "ui.actions",
                         "cover.themed",
                         "ui.cover",
                         "process.launch",
                         "process.messages",
                         "process.platformSpecific",
                         "server.intercept",
                         "files.references",
                         "files.dialogs",
                         "files.io",
                         "files.media",
                         "net.downloads",
                         "lyrics.resolvers",
                         "lyrics.candidates",
                         "lyrics.write",
                         "playback.audioSource",
                         "playback.remoteOutput",
                         "playback.favorites",
                         "playback.queues",
                         "lifecycle",
                         "operations",
                         "playback.controls",
                         "playback.media.read",
                         "playback.queue",
                         "playback.lyrics",
                         "playback.lyrics.snap",
                         "playback.climax",
                         "playback.abLoop",
                         "playback.dynamicCover",
                         "appearance.read",
                         "commands",
                         "events",
                         "timers",
                         "ui.pages",
                         "ui.titlebar",
                         "ui.playerbar",
                         "tasks",
                         "tasks.full",
                         "ui.sidebar",
                         "ui.shortcuts",
                         "ui.songMenu",
                         "input.shortcuts",
                         "ui.toast",
                         "ui.scroll",
                         "lyrics.effects",
                         "kugou.api",
                         "kugou.playlistSpecialId",
                         "kugou.verification",
                         "storage",
                         "storage.sqlite",
                         "storage.removeOnUninstall",
                         "backups.operations",
                         "backups.providers",
                         "net.request",
                         "net.tcp",
                         "net.webServer",
                         "net.webSocket",
                         "net.webSocket.client",
                         "windows.custom",
                         "permissions.resources",
                         "ui.settings",
                         "plugins.dependencies",
                         "plugins.services",
                         "plugins.catalog",
                         "plugins.commands",
                         "plugins.management",
                         "audio.dsp.install",
                         "audio.dsp.removeOnUninstall",
                         "audio.spectrum",
                         "audio.spectrum.frames",
                         "ui.surfaces",
                         "ui.state",
                         "ui.parts",
                         "ui.parts.changes",
                         "playback.currentTrack",
                         "playback.properties",
                         "ui.parts.scrollPosition",
                         "ui.composition",
                         "ui.models",
                         "ui.models.context",
                         "ui.models.placement",
                         "ui.models.columns",
                         "ui.models.transactions",
                         "ui.transactions",
                         "ui.styles",
                         "appearance.themes",
                         "appearance.themeControls",
                         "appearance.settingsInheritance",
                         "appearance.liquidGlass",
                         "appearance.snapshot",
                         "appearance.fonts",
                         "ui.lyricsPage",
                         "ui.lyricsPage.hostBackground",
                         "windows.floating",
                         "playback.context",
                         "playback.lyrics.metadata",
                         "assets.images",
                         "assets.imageDrop",
                         "assets.imageBatches",
                         "assets.fonts",
                         "assets.sampleImage",
                         "assets.sourceDimensions",
                         "assets.animation",
                         "assets.staticSvg",
                         "assets.imageArchives",
                         "graphics.pointMesh",
                         "graphics.imageCapture",
                         "appearance.metadata",
                         "appearance.lyricIcons",
                         "ui.presentationClosing",
                         "ui.presentationVisibility",
                         "kugou.authSnapshot",
                         "ui.dialogs",
                         "ui.dialogs.height",
                         "ui.dialogs.loading",
                         "input.touchpad",
                         "clipboard.write",
                         "clipboard.writeImageCapture",
                         "clipboard.read",
                         "clipboard.changed",
                         "sharing.resolvers",
                         "sharing.handlers",
                         "sharing.operations"};
#ifdef ECHO_HAS_ICU_SEGMENTATION
    features.append("text.segmentation");
#endif
    return features;
}
QStringList PluginPackage::supportedCapabilities()
{
    return {"graphics",
            "localFiles",
            "downloads",
            "unrestrictedNetwork",
            "audioSpectrum",
            "audioSource",
            "remoteOutput",
            "remoteDirect",
            "mediaRead",
            "lyrics",
            "lyricEffects",
            "kugouApi",
            "kugouAuth",
            "kugouVerification",
            "backups",
            "sqlite",
            "theme",
            "lyricsPage",
            "tcp",
            "webServer",
            "webSocket",
            "windows",
            "process",
            "serverIntercept",
            "navigation",
            "hostSettings",
            "cover",
            "appearance",
            "appIcons",
            "clipboardRead",
            "backdropRead",
            "sharing",
            "pluginsRead",
            "pluginsControl",
            "nativeTouchpad",
            "dspInstall"};
}
namespace
{
bool rangeContains(const QString &range, const QVersionNumber &version)
{
    // SDK v1 deliberately specifies comparator intersections, not npm's entire
    // grammar. Unsupported syntax fails closed instead of ignoring a constraint.
    if (range.isEmpty())
        return false;
    const QRegularExpression expression("^(>=|<=|>|<|=)?([0-9]+\\.[0-9]+\\.[0-9]+)$");
    for (const auto &part : range.split(' ', Qt::SkipEmptyParts)) {
        const auto match = expression.match(part);
        if (!match.hasMatch())
            return false;
        const int comparison =
            QVersionNumber::compare(version, QVersionNumber::fromString(match.captured(2)));
        const auto op = match.captured(1);
        if ((op == ">=" && comparison < 0) || (op == "<=" && comparison > 0) ||
            (op == ">" && comparison <= 0) || (op == "<" && comparison >= 0) ||
            ((op.isEmpty() || op == "=") && comparison != 0))
            return false;
    }
    return true;
}
bool strings(const QJsonValue &value, QStringList &out)
{
    if (!value.isArray())
        return false;
    for (const auto &item : value.toArray()) {
        if (!item.isString() || item.toString().isEmpty() || out.contains(item.toString()))
            return false;
        out.append(item.toString());
    }
    return true;
}
} // namespace
bool PluginPackage::validVersionRange(const QString &range)
{
    return QRegularExpression("^(>=|<=|>|<|=)?[0-9]+\\.[0-9]+\\.[0-9]+( "
                              "+(>=|<=|>|<|=)?[0-9]+\\.[0-9]+\\.[0-9]+)*$")
        .match(range)
        .hasMatch();
}
bool PluginPackage::versionMatches(const QString &range, const QString &version)
{
    return validVersionRange(range) &&
           QRegularExpression("^[0-9]+\\.[0-9]+\\.[0-9]+$").match(version).hasMatch() &&
           rangeContains(range, QVersionNumber::fromString(version));
}
QString PluginPackage::resolve(const QString &relative) const
{
    if (relative.isEmpty() || QDir::isAbsolutePath(relative) || relative.contains('\\'))
        return {};
    const auto clean = QDir::cleanPath(relative);
    if (clean == ".." || clean.startsWith("../") || clean == ".")
        return {};
    const auto path = QFileInfo(QDir(root).filePath(clean)).canonicalFilePath();
    return path.startsWith(root + '/') && QFileInfo(path).isFile() ? path : QString();
}
PluginPackage PluginPackage::inspectManifest(const QByteArray &bytes)
{
    PluginPackage result;
    auto fail = [&](const QString &message) {
        result.error = message;
        return result;
    };
    QJsonParseError parse;
    const auto document = QJsonDocument::fromJson(bytes, &parse);
    if (parse.error != QJsonParseError::NoError || !document.isObject())
        return fail("Invalid manifest JSON");
    const auto object = document.object();
    if (object.contains("distribution"))
        return fail("Distribution metadata must remain outside the plugin package");
    result.manifest = object.toVariantMap();
    result.id = object.value("id").toString();
    result.name = object.value("name").toString();
    result.version = object.value("version").toString();
    result.entry = object.value("entry").toString();
    if (object.value("format").toString() != "echomod" ||
        object.value("schemaVersion").toInt() != 1 || object.value("kind").toString() != "qml-js" ||
        !PluginPaths::validId(result.id) || result.name.isEmpty() || result.name.size() > 256 ||
        !QRegularExpression("^[0-9]+\\.[0-9]+\\.[0-9]+$").match(result.version).hasMatch() ||
        !result.entry.endsWith(".mjs") || QDir::isAbsolutePath(result.entry) ||
        result.entry.contains("..") || result.entry.contains('\\'))
        return fail("Invalid SDK v1 manifest fields");
    if (object.contains("windows")) {
        if (!object.value("windows").isArray() || object.value("windows").toArray().size() > 16)
            return fail("Invalid plugin windows");
        QSet<QString> ids;
        for (const auto &value : object.value("windows").toArray()) {
            if (!value.isObject())
                return fail("Invalid window definition");
            const auto window = value.toObject();
            const auto id = window.value("id").toString();
            const auto component = window.value("component").toString();
            if (!QRegularExpression("^[a-z][a-z0-9.-]{0,63}$").match(id).hasMatch() ||
                ids.contains(id) || component.isEmpty() || !component.endsWith(".qml") ||
                component.contains("..") || component.contains('\\') ||
                QDir::isAbsolutePath(component))
                return fail("Invalid window id/component");
            ids.insert(id);
            for (auto it = window.begin(); it != window.end(); ++it) {
                const auto key = it.key();
                if (QStringList{"id", "component"}.contains(key))
                    continue;
                if (key == "title") {
                    if (!it.value().isString() || it.value().toString().size() > 256)
                        return fail("Invalid window title");
                } else if (key == "position") {
                    if (!QStringList{"center", "top-center"}.contains(it.value().toString()))
                        return fail("Invalid window position");
                } else if (QStringList{"transparent", "alwaysOnTop", "skipTaskbar", "resizable",
                                       "movable", "rememberBounds", "allowOutsideWorkArea",
                                       "acceptFirstMouse"}
                               .contains(key)) {
                    if (!it.value().isBool())
                        return fail("Invalid window flag");
                } else if (QStringList{"defaultWidth", "defaultHeight", "minWidth", "minHeight",
                                       "maxWidth", "maxHeight"}
                               .contains(key)) {
                    if (!it.value().isDouble() || it.value().toDouble() < 32 ||
                        it.value().toDouble() > 8192 || it.value().toDouble() != it.value().toInt())
                        return fail("Invalid window dimensions");
                } else
                    return fail("Unknown window field: " + key);
            }
            if (window.value("minWidth").toInt(64) > window.value("maxWidth").toInt(8192) ||
                window.value("minHeight").toInt(64) > window.value("maxHeight").toInt(8192))
                return fail("Invalid window size range");
        }
    }
    const auto readDependencies = [&](const QString &key, QMap<QString, QString> &out) {
        if (!object.contains(key))
            return true;
        if (!object.value(key).isObject() || object.value(key).toObject().size() > 128)
            return false;
        const auto values = object.value(key).toObject();
        for (auto it = values.begin(); it != values.end(); ++it) {
            if (it.key() == result.id ||
                !QRegularExpression("^[a-z][a-z0-9.-]{1,127}$").match(it.key()).hasMatch() ||
                !it.value().isString() || !validVersionRange(it.value().toString()))
                return false;
            out.insert(it.key(), it.value().toString());
        }
        return true;
    };
    if (!readDependencies("dependencies", result.dependencies) ||
        !readDependencies("optionalDependencies", result.optionalDependencies) ||
        !readDependencies("conflicts", result.conflicts))
        return fail("Invalid plugin dependency declaration");
    for (const auto &id : result.dependencies.keys())
        if (result.optionalDependencies.contains(id) || result.conflicts.contains(id))
            return fail("Contradictory plugin dependency declaration: " + id);
    for (const auto &id : result.optionalDependencies.keys())
        if (result.conflicts.contains(id))
            return fail("Contradictory optional plugin dependency: " + id);
    for (const auto &key : {QStringLiteral("loadAfter"), QStringLiteral("loadBefore")}) {
        QStringList values;
        if (object.contains(key) && (!strings(object.value(key), values) || values.size() > 128))
            return fail("Invalid plugin load order");
        for (const auto &id : values)
            if (id == result.id ||
                !QRegularExpression("^[a-z][a-z0-9.-]{1,127}$").match(id).hasMatch())
                return fail("Invalid plugin load order target");
        (key == "loadAfter" ? result.loadAfter : result.loadBefore) = values;
    }
    QStringList tags;
    if (object.contains("tags") && (!strings(object.value("tags"), tags) || tags.size() > 12))
        return fail("Invalid plugin tags");
    for (const auto &tag : tags)
        if (tag.size() > 64)
            return fail("Plugin tag exceeds 64 characters");
    if (object.contains("changelog")) {
        const auto changelog = object.value("changelog");
        if (!changelog.isString() || changelog.toString().trimmed().isEmpty() ||
            changelog.toString().size() > 8192)
            return fail("Invalid plugin changelog");
    }
    if (object.contains("icon") &&
        (!object.value("icon").isString() || object.value("icon").toString().contains("..") ||
         QDir::isAbsolutePath(object.value("icon").toString()) ||
         object.value("icon").toString().contains('\\')))
        return fail("Invalid plugin icon path");
    const auto requirements = object.value("requires").toObject();
    for (auto it = requirements.begin(); it != requirements.end(); ++it)
        if (it.key() != "hostVersion" && it.key() != "sdkVersion" && it.key() != "features" &&
            it.key() != "platforms")
            return fail("Unknown required compatibility field: " + it.key());
    if (!strings(object.value("capabilities"), result.capabilities) ||
        !strings(requirements.value("features"), result.features))
        return fail("Capabilities and required features must be unique string arrays");
    if (result.features.contains("audio.dsp.removeOnUninstall") &&
        !result.capabilities.contains("dspInstall"))
        return fail("audio.dsp.removeOnUninstall requires dspInstall capability");
    if (result.capabilities.contains("dspInstall") &&
        !result.features.contains("audio.dsp.install"))
        return fail("dspInstall requires audio.dsp.install feature");
    if (result.capabilities.contains("pluginsControl") &&
        !result.capabilities.contains("pluginsRead"))
        return fail("pluginsControl requires pluginsRead capability");
    if (result.capabilities.contains("pluginsRead") &&
        !result.features.contains("plugins.management"))
        return fail("pluginsRead requires plugins.management feature");
    if (object.contains("graphicsLimits")) {
        const auto raw = object.value("graphicsLimits");
        const QMap<QString, qint64> maximum{{"logicalBytes", 256ll * 1024 * 1024},
                                            {"nativeBytes", 512ll * 1024 * 1024},
                                            {"renderTargetBytes", 768ll * 1024 * 1024},
                                            {"maxCommands", 128}};
        if (!raw.isObject() || raw.toObject().size() != maximum.size())
            return fail("Graphics limits require four explicit numeric limits");
        const auto limits = raw.toObject();
        for (auto it = maximum.begin(); it != maximum.end(); ++it) {
            const auto value = limits.value(it.key());
            const double n = value.toDouble();
            if (!value.isDouble() || !std::isfinite(n) || n != std::floor(n) || n < 1 ||
                n > it.value())
                return fail("Invalid graphics limit: " + it.key());
        }
        if (!result.features.contains("graphics.limits"))
            return fail("Graphics limits require graphics.limits feature");
        if (!result.capabilities.contains("graphics"))
            return fail("Graphics limits require graphics capability");
    }
    if (requirements.contains("platforms")) {
        QStringList platforms;
        if (!strings(requirements.value("platforms"), platforms) || platforms.isEmpty() ||
            platforms.size() > 6)
            return fail("Required platforms must be a non-empty unique string array");
        for (const auto &platform : platforms)
            if (isTarget(platform) != isTarget(platforms.first()) ||
                (!isTarget(platform) && platform != "windows" && platform != "macos" &&
                 platform != "linux"))
                return fail("Unknown required platform: " + platform);
        result.platforms = platforms;
        if (!result.features.contains("manifest.platforms"))
            return fail("Platform declarations require the manifest.platforms feature");
    }
    if (!object.value("windows").toArray().isEmpty() && !result.capabilities.contains("windows"))
        return fail("Window declarations require windows capability");
    const auto contexts = object.value("contexts").toArray();
    if (contexts != QJsonArray{"main"}) {
        result.incompatible = true;
        return fail("This runtime currently provides the main context only");
    }
    if (!result.platforms.isEmpty() && !result.platforms.contains(currentPlatform()) &&
        !result.platforms.contains(currentTarget())) {
        result.incompatible = true;
        result.platformIncompatible = true;
        return fail(
            QObject::tr("此插件仅支持 %1，当前平台为 %2")
                .arg(result.platformLabel(),
                     platformName(isTarget(result.platforms.first()) && !currentTarget().isEmpty()
                                      ? currentTarget()
                                      : currentPlatform())));
    }
    QStringList versionErrors;
    const auto hostRange = requirements.value("hostVersion").toString();
    const auto sdkRange = requirements.value("sdkVersion").toString();
    if (!rangeContains(hostRange, hostVersion()))
        versionErrors.append(QObject::tr("需要 EchoMusicNext %1，当前版本为 %2")
                                 .arg(hostRange.isEmpty() ? QObject::tr("未声明") : hostRange,
                                      hostVersion().toString()));
    if (!rangeContains(sdkRange, sdkVersion()))
        versionErrors.append(QObject::tr("需要插件 SDK %1，当前版本为 %2")
                                 .arg(sdkRange.isEmpty() ? QObject::tr("未声明") : sdkRange,
                                      sdkVersion().toString()));
    if (!versionErrors.isEmpty()) {
        result.incompatible = true;
        result.versionIncompatible = true;
        return fail(QObject::tr("版本不兼容：%1").arg(versionErrors.join(QStringLiteral("；"))));
    }
    for (const auto &feature : result.features)
        if (!supportedFeatures().contains(feature)) {
            result.incompatible = true;
            return fail("Required feature is unavailable: " + feature);
        }
    for (const auto &capability : result.capabilities)
        if (!supportedCapabilities().contains(capability)) {
            result.incompatible = true;
            return fail("Required capability is unavailable: " + capability);
        }
    return result;
}
PluginPackage PluginPackage::importDirectory(const QString &source, const QString &packages,
                                             const QString &installationId)
{
    if (QFileInfo(source).isFile()) {
        PluginPackage failed;
        failed.installationId = installationId;
        if (!source.endsWith(".echomod", Qt::CaseInsensitive)) {
            failed.error = "Expected an .echomod package";
            return failed;
        }
        QTemporaryDir staging;
        failed.error = staging.isValid()
                           ? extractArchive(source, staging.path())
                           : QStringLiteral("Cannot create plugin extraction directory");
        if (!failed.error.isEmpty())
            return failed;
        return importDirectory(staging.path(), packages, installationId);
    }
    PluginPackage result;
    result.installationId = installationId;
    result.root = QFileInfo(source).canonicalFilePath();
    auto fail = [&](const QString &message) {
        result.error = message;
        return result;
    };
    if (result.root.isEmpty() || !QFileInfo(result.root).isDir())
        return fail("Package directory does not exist");
    QFile manifestFile(result.root + "/manifest.json");
    if (!manifestFile.open(QIODevice::ReadOnly) || manifestFile.size() > 256 * 1024)
        return fail("Missing or oversized manifest.json");
    const auto manifestBytes = manifestFile.readAll();
    const auto inspected = inspectManifest(manifestBytes);
    result = inspected;
    result.root = QFileInfo(source).canonicalFilePath();
    result.installationId = installationId;
    if (!result.error.isEmpty())
        return result;
    if (result.resolve(result.entry).isEmpty())
        return fail("Missing package entry");
    for (const auto &window : result.manifest.value("windows").toList())
        if (result.resolve(window.toMap().value("component").toString()).isEmpty())
            return fail("Missing window component");
    QStringList files;
    QDirIterator iterator(result.root,
                          QDir::Files | QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot,
                          QDirIterator::Subdirectories);
    qint64 bytes = 0;
    while (iterator.hasNext()) {
        iterator.next();
        const auto info = iterator.fileInfo();
        if (info.isSymLink())
            return fail("Package symlinks are not supported");
        if (!info.isFile())
            continue;
        bytes += info.size();
        if (bytes > 128 * 1024 * 1024 || files.size() >= 4096)
            return fail("Package exceeds 128 MiB or 4096 files");
        files.append(QDir(result.root).relativeFilePath(info.filePath()));
    }
    std::sort(files.begin(), files.end());
    const auto captureError =
        captureDirectory(result.root, files, manifestBytes, {}, result.contentHash);
    if (!captureError.isEmpty())
        return fail(captureError);
    const auto parent = QDir(packages).absoluteFilePath(result.id);
    auto destination = parent + '/' + installationId + '-' + result.contentHash;
    if (!QDir().mkpath(parent))
        return fail("Cannot create package store");
    if (QDir(destination).exists()) {
        QString cachedHash;
        const auto cacheInfo = QFileInfo(destination);
        const auto cacheError =
            cacheInfo.isSymLink() || cacheInfo.isJunction()
                ? QStringLiteral("Package image is a symlink")
                : captureDirectory(destination, files, manifestBytes, {}, cachedHash);
        // An active scope may still lease the old URL. Publish a repair at a new
        // URL and let the existing retirement owner reclaim the corrupt image.
        if (!cacheError.isEmpty() || cachedHash != result.contentHash)
            destination += "-repair-" + QUuid::createUuid().toString(QUuid::WithoutBraces);
    }
    if (!QDir(destination).exists()) {
        QTemporaryDir staging(parent + "/.capture-XXXXXX");
        if (!staging.isValid())
            return fail("Cannot create package staging directory");
        QString copiedHash;
        const auto copyError =
            captureDirectory(result.root, files, manifestBytes, staging.path(), copiedHash);
        if (!copyError.isEmpty())
            return fail(copyError);
        // The source may change between validation and the bounded copy. Never
        // publish bytes under an identity computed from a different revision.
        if (copiedHash != result.contentHash)
            return fail("Package changed while creating its runtime image; retry import");
        if (!QDir().rename(staging.path(), destination))
            return fail("Cannot publish installed package");
        staging.setAutoRemove(false);
    }
    result.root = QFileInfo(destination).canonicalFilePath();
    return result;
}
} // namespace EchoMusic
