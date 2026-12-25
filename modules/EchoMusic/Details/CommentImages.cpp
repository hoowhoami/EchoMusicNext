#include "CommentsController.h"
#include "QmlImageNetworkFactory.h"
#include <QBuffer>
#include <QClipboard>
#include <QColorSpace>
#include <QFile>
#include <QGuiApplication>
#include <QImageReader>
#include <QMimeData>
#include <QNetworkAccessManager>
#include <QPainter>
#include <QtConcurrentRun>
#include <initializer_list>

namespace EchoMusic
{
namespace
{
constexpr int MiB = 1024 * 1024;
constexpr int maxUploadBytes = 10 * MiB;
QByteArray encode(const QImage &image, const char *format, int quality = -1)
{
    QByteArray data;
    QBuffer buffer(&data);
    buffer.open(QIODevice::WriteOnly);
    if (!image.save(&buffer, format, quality))
        return {};
    return data;
}
QImage decode(QByteArray &bytes, QByteArray *sourceFormat = nullptr)
{
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    reader.setAutoTransform(true);
    const auto format = reader.format();
    if (format != "jpeg" && format != "png" && format != "webp")
        return {};
    const auto size = reader.size();
    if (size.isEmpty() || qint64(size.width()) * size.height() > 64000000)
        return {};
    if (size.width() > 2048 || size.height() > 2048)
        reader.setScaledSize(size.scaled(2048, 2048, Qt::KeepAspectRatio));
    if (sourceFormat)
        *sourceFormat = format;
    return reader.read();
}
} // namespace
CommentsController::Picture CommentsController::prepare(const QUrl &url, QString &error)
{
    QFile file(url.toLocalFile());
    if (!url.isLocalFile() || !file.open(QIODevice::ReadOnly)) {
        error = tr("图片读取失败");
        return {};
    }
    auto input = file.read(15 * MiB + 1);
    if (input.size() > 15 * MiB) {
        error = tr("图片不能超过 15MB");
        return {};
    }
    QByteArray format;
    auto image = decode(input, &format);
    if (image.isNull()) {
        error = tr("无法解析图片，仅支持 JPG、PNG、WebP");
        return {};
    }
    // Work only from the decoded pixels. Never upload the original file or copy the
    // decoded image's metadata (for example EXIF GPS or PNG text) into the new image.
    if (image.colorSpace().isValid())
        image.convertToColorSpace(QColorSpace::SRgb);
    const bool hasAlpha = image.hasAlphaChannel();
    QImage pixels(image.size(), hasAlpha ? QImage::Format_ARGB32 : QImage::Format_RGB32);
    if (pixels.isNull()) {
        error = tr("图片处理失败，请更换较小的图片");
        return {};
    }
    {
        QPainter painter(&pixels);
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.drawImage(0, 0, image);
    }

    // Prefer the format found in the bytes, not the file name. If WebP is not
    // writable, or cannot fit, fall back without losing transparency.
    const auto encodeWithQualities = [&pixels](const char *format,
                                               std::initializer_list<int> qualities) {
        for (int quality : qualities) {
            const auto result = encode(pixels, format, quality);
            if (result.isEmpty())
                break;
            if (result.size() <= maxUploadBytes)
                return result;
        }
        return QByteArray{};
    };
    QByteArray bytes;
    if (format == "webp")
        bytes = encodeWithQualities("WEBP", {100, 90, 75, 60, 45});
    if (bytes.isEmpty() && format != "png" && !hasAlpha)
        bytes = encodeWithQualities("JPEG", {90, 75, 60, 45});
    if (bytes.isEmpty()) {
        // Keep PNG lossless at the decoded size whenever it fits. If it is too
        // large, reduce dimensions rather than switching to lossy JPEG.
        while (!pixels.isNull()) {
            bytes = encode(pixels, "PNG");
            if (bytes.size() <= maxUploadBytes)
                break;
            const auto size =
                QSize(qMax(1, pixels.width() * 3 / 4), qMax(1, pixels.height() * 3 / 4));
            if (size == pixels.size())
                break;
            pixels = pixels.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        }
    }
    if (bytes.isEmpty() || bytes.size() > maxUploadBytes) {
        error = tr("图片处理失败，请更换较小的图片");
        return {};
    }
    const auto uploaded = QImage::fromData(bytes);
    if (uploaded.isNull()) {
        error = tr("图片处理失败，请更换较小的图片");
        return {};
    }
    const auto preview =
        encode(uploaded.scaled(112, 112, Qt::KeepAspectRatio, Qt::SmoothTransformation), "PNG");
    if (preview.isEmpty()) {
        error = tr("图片处理失败，请更换较小的图片");
        return {};
    }
    return {bytes,
            "data:image/png;base64," + QString::fromLatin1(preview.toBase64()),
            {},
            uploaded.size()};
}
QStringList CommentsController::imagePreviews() const
{
    QStringList previews;
    for (const auto &image : m_images)
        previews.append(image.preview);
    return previews;
}
void CommentsController::addImages(const QList<QUrl> &files)
{
    if (!active() || m_closed || busy() || files.isEmpty())
        return;
    const auto room = 9 - m_images.size();
    if (files.size() > room)
        emit notice(tr("最多添加 9 张图片"), true);
    if (room <= 0)
        return;
    m_preparing = true;
    const auto epoch = m_epoch;
    (void)QtConcurrent::run([selected = files.mid(0, room)] {
        QList<Picture> pictures;
        QString error;
        for (const auto &url : selected) {
            auto picture = prepare(url, error);
            if (!picture.bytes.isEmpty())
                pictures.append(std::move(picture));
        }
        return std::make_pair(pictures, error);
    }).then(this, [this, epoch](const std::pair<QList<Picture>, QString> &result) {
        if (epoch != m_epoch)
            return;
        m_preparing = false;
        if (active() && !result.first.isEmpty()) {
            m_images.append(result.first);
            emit imagePreviewsChanged();
        }
        if (!result.second.isEmpty())
            emit notice(result.second, true);
        emit changed();
    });
    emit changed();
}
void CommentsController::removeImage(int index)
{
    if (busy() || index < 0 || index >= m_images.size())
        return;
    m_images.removeAt(index);
    emit imagePreviewsChanged();
    emit changed();
}
void CommentsController::cancelCopy()
{
    ++m_copyRevision;
    if (m_copyReply) {
        auto *reply = m_copyReply.data();
        m_copyReply = nullptr;
        reply->abort();
    }
}
void CommentsController::copyContent(QObject *host, const QString &text, const QUrl &image)
{
    if (!active() || m_closed)
        return;
    cancelCopy();
    if (image.isEmpty()) {
        if (text.isEmpty())
            return;
        QGuiApplication::clipboard()->setText(text);
        emit notice(tr("已复制到剪贴板"), false);
        return;
    }
    auto *engine = qmlEngine(host);
    auto *factory =
        engine ? dynamic_cast<QmlImageNetworkFactory *>(engine->networkAccessManagerFactory())
               : nullptr;
    if (!factory || !image.isValid() || (image.scheme() != "https" && image.scheme() != "http") ||
        !image.host().endsWith(".kugou.com") || !image.userInfo().isEmpty() || image.port() != -1) {
        emit notice(tr("复制图片失败"), true);
        return;
    }
    auto *network = factory->createImageClient(this, 10 * MiB);
    auto *reply = network->get(QNetworkRequest(image));
    m_copyReply = reply;
    const auto revision = m_copyRevision;
    connect(reply, &QNetworkReply::finished, this, [this, reply, network, revision, text] {
        network->deleteLater();
        if (revision != m_copyRevision)
            return;
        m_copyReply = nullptr;
        if (reply->error() != QNetworkReply::NoError) {
            emit notice(tr("复制图片失败"), true);
            return;
        }
        (void)QtConcurrent::run([bytes = reply->readAll(), mixed = !text.isEmpty()]() mutable {
            auto bitmap = decode(bytes);
            return std::make_pair(bitmap, mixed ? encode(bitmap, "PNG").toBase64() : QByteArray{});
        }).then(this, [this, text, revision](const std::pair<QImage, QByteArray> &result) {
            if (revision != m_copyRevision || !active())
                return;
            if (result.first.isNull()) {
                emit notice(tr("复制图片失败"), true);
                return;
            }
            auto *mime = new QMimeData;
            mime->setImageData(result.first);
            if (!text.isEmpty()) {
                mime->setText(text);
                mime->setHtml("<div>" + text.toHtmlEscaped().replace("\n", "<br>") +
                              "<br><img src=\"data:image/png;base64," +
                              QString::fromLatin1(result.second) + "\"></div>");
            }
            QGuiApplication::clipboard()->setMimeData(mime);
            emit notice(tr("已复制到剪贴板"), false);
        });
    });
}
} // namespace EchoMusic
