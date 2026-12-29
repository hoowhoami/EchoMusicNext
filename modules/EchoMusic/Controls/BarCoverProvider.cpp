#include "BarCoverProvider.h"
#include <QBuffer>
#include <QImageReader>
#include <QMutex>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPointer>
#include <QQuickWindow>
#include <QThreadPool>

namespace EchoMusic
{
namespace
{
constexpr QSize Size(BarCoverProvider::Side, BarCoverProvider::Side);

bool eligible(const QUrl &url)
{
    return url.isValid() && (url.scheme() == "http" || url.scheme() == "https") &&
           (url.host() == "imge.kugou.com" || url.host() == "imgessl.kugou.com") &&
           url.port() < 0 && url.userInfo().isEmpty() && !url.hasQuery() && !url.hasFragment() &&
           url.path().startsWith("/stdmusic/800/") &&
           url.path().endsWith(".jpg", Qt::CaseInsensitive);
}

// No resizing, rotation, format conversion or re-encoding. Unexpected CDN
// responses are left to the ordinary Image path with its original options.
QImage decode(const QByteArray &bytes)
{
    QBuffer buffer;
    buffer.setData(bytes);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    if (reader.format() != "jpeg" || reader.size() != Size ||
        reader.transformation() != QImageIOHandler::TransformationNone)
        return {};
    auto image = reader.read();
    return image.size() == Size && image.format() == QImage::Format_RGB32 ? image : QImage{};
}

class BarTexture final : public QQuickTextureFactory
{
public:
    BarTexture(QImage pixels, QByteArray jpeg)
        : m_pixels(std::move(pixels)), m_jpeg(std::move(jpeg))
    {
    }
    QSize textureSize() const override
    {
        return Size;
    }
    int textureByteCount() const override
    {
        return BarCoverProvider::PixelBytes;
    }
    QImage image() const override
    {
        QMutexLocker lock(&m_mutex);
        // Cached Image consumers query colorSpace() through image() on the
        // GUI thread. Once uploaded this is a texture-only provider.
        return m_pixels;
    }
    QSGTexture *createTexture(QQuickWindow *window) const override
    {
        // Qt retains its own upload reference. A second scene graph can
        // recover the same pixels without file access or another HTTP GET.
        auto pixels = image();
        if (pixels.isNull())
            pixels = decode(m_jpeg);
        if (pixels.isNull())
            return nullptr;
        auto *texture = window->createTextureFromImage(pixels, QQuickWindow::TextureCanUseAtlas);
        if (texture) {
            QMutexLocker lock(&m_mutex);
            m_pixels = {};
        }
        return texture;
    }

private:
    mutable QMutex m_mutex;
    mutable QImage m_pixels;
    const QByteArray m_jpeg;
};

class BarResponse final : public QQuickImageResponse
{
public:
    BarResponse(QNetworkAccessManager *client, const QUrl &url)
    {
        moveToThread(client->thread());
        QMetaObject::invokeMethod(
            this,
            [this, client = QPointer(client), url] {
                if (!client || !eligible(url)) {
                    emit finished();
                    return;
                }
                m_reply = client->get(QNetworkRequest(url));
                // The engine can destroy the image client during a pending GET.
                connect(m_reply, &QObject::destroyed, this, &QQuickImageResponse::finished);
                connect(m_reply, &QNetworkReply::finished, this, [this] {
                    auto *reply = m_reply.data();
                    disconnect(reply, &QObject::destroyed, this, &QQuickImageResponse::finished);
                    m_reply = nullptr;
                    reply->deleteLater();
                    if (!reply->isOpen() || reply->error() != QNetworkReply::NoError ||
                        reply->bytesAvailable() >= BarCoverProvider::PixelBytes) {
                        emit finished();
                        return;
                    }
                    m_bytes = reply->readAll();
                    QThreadPool::globalInstance()->start([this] {
                        m_pixels = decode(m_bytes);
                        emit finished();
                    });
                });
            },
            Qt::QueuedConnection);
    }
    void cancel() override
    {
        // Abort completes through the same finished handler. Once decoding
        // has started Qt must keep the response alive until the worker exits.
        QMetaObject::invokeMethod(
            this,
            [this] {
                if (m_reply)
                    m_reply->abort();
            },
            Qt::QueuedConnection);
    }
    QString errorString() const override
    {
        return m_pixels.isNull() ? QStringLiteral("Unavailable bar JPEG") : QString{};
    }
    QQuickTextureFactory *textureFactory() const override
    {
        return m_pixels.isNull() ? nullptr : new BarTexture(m_pixels, m_bytes);
    }

private:
    QPointer<QNetworkReply> m_reply;
    QByteArray m_bytes;
    QImage m_pixels;
};
} // namespace
QUrl BarCoverProvider::source(const QUrl &url)
{
    if (!eligible(url))
        return url;
    return QUrl::fromEncoded("image://echo-bar-cover/" + url.toEncoded().toHex());
}
QQuickImageResponse *BarCoverProvider::requestImageResponse(const QString &id, const QSize &)
{
    return new BarResponse(m_client, QUrl::fromEncoded(QByteArray::fromHex(id.toLatin1())));
}
} // namespace EchoMusic
