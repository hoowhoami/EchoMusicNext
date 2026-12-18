#include "CommentsController.h"
#include <QBuffer>
#include <QFile>
#include <QImage>
#include <QTemporaryDir>
#include <QtTest>

namespace EchoMusic
{
class DetailsTestAccess
{
public:
    static CommentsController::Picture prepareCommentImage(const QString &path, QString &error)
    {
        return CommentsController::prepare(QUrl::fromLocalFile(path), error);
    }
};
} // namespace EchoMusic

using EchoMusic::DetailsTestAccess;

class CommentImagePrivacyTest final : public QObject
{
    Q_OBJECT
private slots:
    void commentImageUploadStripsMetadata()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        QImage photo(24, 12, QImage::Format_RGB32);
        photo.fill(Qt::red);
        for (int y = 0; y < photo.height(); ++y) {
            for (int x = 12; x < photo.width(); ++x)
                photo.setPixelColor(x, y, Qt::blue);
        }
        QByteArray jpeg;
        QBuffer buffer(&jpeg);
        QVERIFY(buffer.open(QIODevice::WriteOnly));
        QVERIFY(photo.save(&buffer, "JPEG"));
        buffer.close();
        // JPEG APP1 fixture: TIFF orientation 6 (90 degrees clockwise) and fake GPS latitude.
        jpeg.insert(2, QByteArray::fromHex(
            "ffe1006445786966000049492a00080000000200120103000100000006000000"
            "25880400010000002600000000000000020001000200020000004e0000000200"
            "050003000000440000000000000025000000010000000d000000010000001100"
            "000001000000"));
        QFile jpegFile(dir.filePath("oriented.jpg"));
        QVERIFY(jpegFile.open(QIODevice::WriteOnly));
        QCOMPARE(jpegFile.write(jpeg), jpeg.size());
        jpegFile.close();

        QImage icon(32, 32, QImage::Format_ARGB32);
        icon.fill(Qt::transparent);
        icon.setPixelColor(16, 16, QColor(255, 0, 0, 128));
        constexpr auto marker = "synthetic-private-comment-marker";
        icon.setText("Comment", marker);
        const auto pngPath = dir.filePath("transparent.png");
        QVERIFY(icon.save(pngPath));
        QCOMPARE(QImage(pngPath).text("Comment"), QString::fromLatin1(marker));

        QString error;
        const auto jpegUpload = DetailsTestAccess::prepareCommentImage(jpegFile.fileName(), error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        const auto &photoBytes = jpegUpload.bytes;
        QVERIFY(!photoBytes.contains("Exif"));
        const auto uploadPhoto = QImage::fromData(photoBytes, "JPEG");
        QCOMPARE(uploadPhoto.size(), QSize(12, 24));
        QVERIFY(uploadPhoto.pixelColor(6, 3).red() > 200);
        QVERIFY(uploadPhoto.pixelColor(6, 20).blue() > 200);

        const auto pngUpload = DetailsTestAccess::prepareCommentImage(pngPath, error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        const auto &iconBytes = pngUpload.bytes;
        QVERIFY(!iconBytes.contains(marker));
        const auto uploadIcon = QImage::fromData(iconBytes, "PNG");
        QCOMPARE(uploadIcon.size(), icon.size());
        QVERIFY(uploadIcon.textKeys().isEmpty());
        QCOMPARE(uploadIcon.pixelColor(0, 0).alpha(), 0);
        QCOMPARE(uploadIcon.pixelColor(16, 16).alpha(), 128);
        const auto previewBytes = pngUpload.preview.toLatin1();
        const auto preview = QImage::fromData(
            QByteArray::fromBase64(previewBytes.mid(previewBytes.indexOf(',') + 1)), "PNG");
        QVERIFY(!preview.isNull());
        QCOMPARE(preview.pixelColor(0, 0).alpha(), 0);
    }

    void largeTransparentImageStaysTransparent()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto filePath = dir.filePath("wide.png");
        QImage wide(2304, 1152, QImage::Format_ARGB32);
        wide.fill(Qt::transparent);
        QVERIFY(wide.save(filePath));
        QString error;
        const auto result = DetailsTestAccess::prepareCommentImage(filePath, error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        const auto uploaded = QImage::fromData(result.bytes, "PNG");
        QCOMPARE(uploaded.size(), QSize(2048, 1024));
        QCOMPARE(uploaded.pixelColor(0, 0).alpha(), 0);
    }
};
QTEST_GUILESS_MAIN(CommentImagePrivacyTest)
#include "CommentImagePrivacyTest.moc"
