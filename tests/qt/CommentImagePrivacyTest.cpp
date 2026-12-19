#include "CommentsController.h"
#include <QBuffer>
#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>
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

    void opaquePngStaysPng()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QImage input(4, 4, QImage::Format_RGB32);
        input.fill(QColor(19, 42, 217));
        input.setPixelColor(1, 1, QColor(201, 63, 7));
        input.setText("Comment", "synthetic-opaque-png-marker");
        const auto filePath = dir.filePath("actually-png.jpg");
        QVERIFY(input.save(filePath, "PNG"));
        QVERIFY(!QImage(filePath).hasAlphaChannel());

        QString error;
        const auto result = DetailsTestAccess::prepareCommentImage(filePath, error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QVERIFY(result.bytes.startsWith("\x89PNG\r\n\x1a\n"));
        const auto output = QImage::fromData(result.bytes, "PNG");
        QCOMPARE(output.size(), input.size());
        QCOMPARE(output.pixelColor(1, 1), input.pixelColor(1, 1));
        QVERIFY(output.textKeys().isEmpty());
        QVERIFY(!result.bytes.contains("synthetic-opaque-png-marker"));
    }

    void transparentWebpKeepsAlphaAndPrefersWebp()
    {
        if (!QImageReader::supportedImageFormats().contains("webp"))
            QSKIP("This Qt build cannot read WebP");
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        // Small lossless WebP with half-opaque red, fully transparent pixels, and dummy XMP.
        const auto input =
            QByteArray::fromHex("524946466600000057454250565038580a000000140000000f00000700005650"
                                "384c170000002f0fc001100f10f31f03180cb160327fe9ce1422fa1f3900584d"
                                "5020280000003c786d703e73796e7468657469632d707269766174652d776562"
                                "702d6d61726b65723c2f786d703e");
        QVERIFY(input.contains("synthetic-private-webp-marker"));
        QFile file(dir.filePath("actually-webp.png"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(input), input.size());
        file.close();

        QString error;
        const auto result = DetailsTestAccess::prepareCommentImage(file.fileName(), error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        if (QImageWriter::supportedImageFormats().contains("webp")) {
            QVERIFY(result.bytes.startsWith("RIFF"));
            QCOMPARE(result.bytes.mid(8, 4), QByteArray("WEBP"));
        } else {
            QVERIFY(result.bytes.startsWith("\x89PNG\r\n\x1a\n"));
        }
        QVERIFY(!result.bytes.contains("synthetic-private-webp-marker"));
        const auto output = QImage::fromData(result.bytes);
        QCOMPARE(output.size(), QSize(16, 8));
        QCOMPARE(output.pixelColor(2, 2).alpha(), 128);
        QCOMPARE(output.pixelColor(12, 2).alpha(), 0);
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
