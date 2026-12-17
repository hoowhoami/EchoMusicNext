#include "CommentsController.h"
#include "QmlImageNetworkFactory.h"
#include <QBuffer>
#include <QClipboard>
#include <QFile>
#include <QGuiApplication>
#include <QImageReader>
#include <QMimeData>
#include <QNetworkAccessManager>
#include <QPainter>
#include <QtConcurrentRun>

namespace EchoMusic
{
namespace
{
constexpr int MiB = 1024 * 1024;
QByteArray encode(const QImage &image, const char *format, int quality = -1)
{
    QByteArray data;
    QBuffer buffer(&data);
    buffer.open(QIODevice::WriteOnly);
    if (!image.save(&buffer, format, quality))
        return {};
    return data;
}
QImage decode(QByteArray &bytes)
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
    auto bytes = file.read(15 * MiB + 1);
    if (bytes.size() > 15 * MiB) {
        error = tr("图片不能超过 15MB");
        return {};
    }
    auto image = decode(bytes);
    if (image.isNull()) {
        error = tr("无法解析图片，仅支持 JPG、PNG、WebP");
        return {};
    }
    QBuffer input(&bytes);
    input.open(QIODevice::ReadOnly);
    const auto original = QImageReader(&input).size();
    if (bytes.size() > 3 * MiB || original.width() > 2048 || original.height() > 2048) {
        QImage flattened(image.size(), QImage::Format_RGB32);
        flattened.fill(Qt::white);
        QPainter(&flattened).drawImage(0, 0, image);
        for (int quality : {90, 75, 60, 45}) {
            bytes = encode(flattened, "JPEG", quality);
            if (bytes.size() <= 10 * MiB)
                break;
        }
    }
    if (bytes.isEmpty() || bytes.size() > 10 * MiB) {
        error = tr("图片处理失败，请更换较小的图片");
        return {};
    }
    const auto preview =
        encode(image.scaled(112, 112, Qt::KeepAspectRatio, Qt::SmoothTransformation), "PNG");
    return {bytes,
            "data:image/png;base64," + QString::fromLatin1(preview.toBase64()),
            {},
            image.size()};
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
    if (!factory || image.scheme() != "https" || !image.host().endsWith(".kugou.com")) {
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
