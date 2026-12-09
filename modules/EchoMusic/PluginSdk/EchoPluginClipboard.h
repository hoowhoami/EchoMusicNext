#pragma once
#include "EchoPluginOperation.h"
#include "EchoPluginRegistration.h"
#include <QJSValue>
Q_MOC_INCLUDE("ImageCapture.h")
namespace EchoMusic
{
class EchoPluginContext;
class ImageCaptureLease;
/// System clipboard writing for text and encoded images; image decoding runs on the
/// worker pool, never in the GUI callback. Reads/subscriptions require their
/// own revocable clipboardRead grant; writing does not grant read access.
class EchoPluginClipboard final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by plugin context")
public:
    explicit EchoPluginClipboard(EchoPluginContext &);
    Q_INVOKABLE EchoMusic::EchoPluginOperation *write(const QString &text);
    /// PNG/JPEG/BMP/WebP bytes; decoded off the GUI thread with a 4096-per-edge and
    /// 16M-pixel budget. The clipboard keeps the decoded image, not the encoding.
    Q_INVOKABLE EchoMusic::EchoPluginOperation *writeImage(const QByteArray &bytes);
    /// Copy a ready capture without Canvas/base64 conversion. Accepted work pins
    /// the file until decoding completes, even if the caller disposes the lease.
    Q_INVOKABLE EchoMusic::EchoPluginOperation *
    writeImageCapture(EchoMusic::ImageCaptureLease *capture);
    Q_INVOKABLE EchoMusic::EchoPluginOperation *read();
    Q_INVOKABLE EchoMusic::EchoPluginRegistration *
    onChanged(const QString &id, const QJSValue &callback, bool immediate = false);

private:
    EchoPluginContext &m_scope;
};
} // namespace EchoMusic
