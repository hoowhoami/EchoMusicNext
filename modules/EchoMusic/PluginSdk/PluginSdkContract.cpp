#include "FloatTexture.h"
#include "NativeShaderEffect.h"
#include "EchoPluginImageDropArea.h"
#include "EchoPluginDialog.h"
#include "PluginSdkContract.h"
#include "EchoPluginContext.h"
#include "EchoBackdropTexture.h"
#include "EchoPluginTask.h"
#include "EchoPluginUiParts.h"
#include "EchoUiContribution.h"
#include "EchoUiModelContribution.h"
#include "EchoUiScope.h"
#include "EchoPluginUiStyles.h"
#include "EchoUiPartMount.h"
#include "EchoGpuSurface.h"
#include "PointMesh.h"
#include "ImageCapture.h"
#include "PresentationScope.h"
#include "EchoPluginAssetArchive.h"
#include <QJsonArray>
#include <QMetaMethod>
#include <QMetaProperty>
#include <QMetaEnum>

namespace EchoMusic
{
namespace
{
QJsonObject describe(const QMetaObject &meta)
{
    QJsonArray properties, methods, enums;
    for (int i = meta.propertyOffset(); i < meta.propertyCount(); ++i) {
        const auto property = meta.property(i);
        properties.append(QJsonObject{{"name", property.name()},
                                      {"type", property.typeName()},
                                      {"writable", property.isWritable()},
                                      {"constant", property.isConstant()}});
    }
    for (int i = meta.methodOffset(); i < meta.methodCount(); ++i) {
        const auto method = meta.method(i);
        if (method.access() != QMetaMethod::Public ||
            method.methodType() == QMetaMethod::Constructor)
            continue;
        QJsonArray parameters;
        for (const auto &parameter : method.parameterTypes())
            parameters.append(QString::fromUtf8(parameter));
        methods.append(QJsonObject{{"name", QString::fromUtf8(method.name())},
                                   {"returnType", method.typeName()},
                                   {"parameters", parameters},
                                   {"signal", method.methodType() == QMetaMethod::Signal}});
    }
    for (int i = meta.enumeratorOffset(); i < meta.enumeratorCount(); ++i) {
        const auto value = meta.enumerator(i);
        QJsonObject keys;
        for (int key = 0; key < value.keyCount(); ++key)
            keys.insert(value.key(key), value.value(key));
        enums.append(QJsonObject{{"name", value.name()}, {"values", keys}});
    }
    return {{"properties", properties}, {"methods", methods}, {"enums", enums}};
}
} // namespace
QJsonObject pluginSdkContract()
{
    QJsonObject types;
    const QMetaObject *publicTypes[] = {&EchoPluginFavorites::staticMetaObject,
                                        &EchoPluginFavoriteProvider::staticMetaObject,
                                        &EchoPluginWebSocketClient::staticMetaObject,
                                        &EchoPluginWebSocketConnection::staticMetaObject,
                                        &EchoPluginImageDropArea::staticMetaObject,
                                        &FloatTexture::staticMetaObject,
                                        &NativeShaderEffect::staticMetaObject,
                                        &EchoGpuSurface::staticMetaObject,
                                        &EchoBackdropTexture::staticMetaObject,
                                        &GlyphRun::staticMetaObject,
                                        &EchoGpuGlyphAtlas::staticMetaObject,
                                        &EchoPluginGraphics::staticMetaObject,
                                        &EchoGpuResource::staticMetaObject,
                                        &EchoPluginAction::staticMetaObject,
                                        &EchoPluginCover::staticMetaObject,
                                        &EchoPluginAppIcons::staticMetaObject,
                                        &EchoPluginSettings::staticMetaObject,
                                        &EchoPluginNavigation::staticMetaObject,
                                        &EchoPluginProcess::staticMetaObject,
                                        &EchoPluginServer::staticMetaObject,
                                        &EchoPluginInterceptRequest::staticMetaObject,
                                        &PluginPermissionStore::staticMetaObject,
                                        &EchoPluginPermissions::staticMetaObject,
                                        &EchoPluginWindow::staticMetaObject,
                                        &EchoPluginTcp::staticMetaObject,
                                        &EchoPluginTcpConnection::staticMetaObject,
                                        &EchoPluginWebServer::staticMetaObject,
                                        &EchoPluginWebSocket::staticMetaObject,
                                        &EchoPluginKugou::staticMetaObject,
                                        &EchoPluginLyricEffects::staticMetaObject,
                                        &EchoPluginAudioSource::staticMetaObject,
                                        &EchoPluginSourceRequest::staticMetaObject,
                                        &EchoPluginPlaylist::staticMetaObject,
                                        &EchoPluginLyrics::staticMetaObject,
                                        &EchoPluginFiles::staticMetaObject,
                                        &EchoPluginMediaLease::staticMetaObject,
                                        &EchoPluginDownloads::staticMetaObject,
                                        &EchoPluginDownload::staticMetaObject,
                                        &AppearanceConfiguration::staticMetaObject,
                                        &EchoPluginAppearance::staticMetaObject,
                                        &EchoPluginAppearanceHandle::staticMetaObject,
                                        &EchoPluginFonts::staticMetaObject,
                                        &EchoPluginText::staticMetaObject,
                                        &EchoPluginAssets::staticMetaObject,
                                        &EchoPluginAssetAnimation::staticMetaObject,
                                        &EchoPluginAssetArchive::staticMetaObject,
                                        &PointMesh::staticMetaObject,
                                        &ImageCapture::staticMetaObject,
                                        &ImageCaptureLease::staticMetaObject,
                                        &PresentationScope::staticMetaObject,
                                        &EchoPluginViewContext::staticMetaObject,
                                        &EchoPluginWindows::staticMetaObject,
                                        &EchoUiBatch::staticMetaObject,
                                        &EchoUiContribution::staticMetaObject,
                                        &EchoUiModelContribution::staticMetaObject,
                                        &EchoUiHostContent::staticMetaObject,
                                        &EchoUiScope::staticMetaObject,
                                        &EchoPluginUiParts::staticMetaObject,
                                        &EchoPluginUiStyles::staticMetaObject,
                                        &EchoUiPartRef::staticMetaObject,
                                        &EchoUiStyleRule::staticMetaObject,
                                        &EchoUiPartMount::staticMetaObject,
                                        &EchoPluginContext::staticMetaObject,
                                        &EchoPluginPlayer::staticMetaObject,
                                        &EchoPluginReadModel::staticMetaObject,
                                        &EchoPluginLyricModel::staticMetaObject,
                                        &EchoPluginDialog::staticMetaObject,
                                        &EchoPluginInput::staticMetaObject,
                                        &EchoPluginTouchpad::staticMetaObject,
                                        &EchoPluginClipboard::staticMetaObject,
                                        &EchoPluginSharing::staticMetaObject,
                                        &EchoPluginShareRequest::staticMetaObject,
                                        &EchoPluginUi::staticMetaObject,
                                        &EchoPluginIo::staticMetaObject,
                                        &EchoPluginBackups::staticMetaObject,
                                        &EchoPluginBackupRequest::staticMetaObject,
                                        &EchoPluginSqlite::staticMetaObject,
                                        &EchoPluginDatabase::staticMetaObject,
                                        &EchoPluginNetwork::staticMetaObject,
                                        &EchoPluginOperation::staticMetaObject,
                                        &EchoPluginRegistration::staticMetaObject,
                                        &EchoPluginTask::staticMetaObject,
                                        &EchoPluginTasks::staticMetaObject,
                                        &EchoPluginShortcuts::staticMetaObject,
                                        &EchoPluginShortcut::staticMetaObject,
                                        &EchoPluginToast::staticMetaObject,
                                        &EchoPluginScroll::staticMetaObject,
                                        &EchoPluginManagement::staticMetaObject,
                                        &EchoPluginRegistry::staticMetaObject,
                                        &EchoPluginAudio::staticMetaObject,
                                        &EchoPluginSpectrum::staticMetaObject,
                                        &EchoPluginSpectrumFrame::staticMetaObject,
                                        &EchoPluginSpectrumSubscription::staticMetaObject};
    for (const auto *meta : publicTypes)
        types.insert(QString::fromUtf8(meta->className()).section("::", -1), describe(*meta));
    return {{"schemaVersion", 1},
            {"hostVersion", PluginPackage::hostVersion().toString()},
            {"sdkVersion", PluginPackage::sdkVersion().toString()},
            {"platform", PluginPackage::currentPlatform()},
            {"target", PluginPackage::currentTarget()},
            {"packageFormat", "echomod"},
            {"qtVersion", QT_VERSION_STR},
            {"module", "echo:plugin-sdk"},
            {"qmlModule", "EchoMusic.PluginSdk"},
            {"contexts", QJsonArray{"main"}},
            {"features", QJsonArray::fromStringList(PluginPackage::supportedFeatures())},
            {"capabilities", QJsonArray::fromStringList(PluginPackage::supportedCapabilities())},
            {"businessMethods", QJsonArray::fromStringList(EchoPluginKugou::methods())},
            {"types", types}};
}
} // namespace EchoMusic
