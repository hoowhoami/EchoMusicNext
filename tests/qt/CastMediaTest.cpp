#include "NetworkMediaConnection.h"
#include "NetworkBootstrap.h"
#include "PlaybackService.h"
#include "cast/DlnaSession.h"
#include <QGuiApplication>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QXmlStreamReader>
#include <QtTest>
using namespace EchoMusic;
namespace EchoMusic
{
class PlaybackServiceTestAccess
{
public:
    static AudioEngine &engine(PlaybackService &player)
    {
        return player.m_engine;
    }
    static int requestedQuality(const PlaybackService &player)
    {
        return int(player.apiQuality());
    }
    static PlaybackSourceRequest &source(PlaybackService &player)
    {
        return player.m_source;
    }
};
class PlaybackSourceRequestTestAccess
{
public:
    static void catalog(PlaybackService &player, const QString &url)
    {
        auto &request = PlaybackServiceTestAccess::source(player);
        request.m_track = player.currentTrack();
        request.publish(
            {{"urls", QJsonArray{"https://outside.invalid/a"}}, {"backup_urls", QJsonArray{url}}},
            "catalog", "higher");
    }
};
class CastServiceTestAccess
{
public:
    static NativeBridge &native(CastService &service)
    {
        return service.m_native;
    }
    static void add(CastService &service, const QJsonObject &device)
    {
        service.upsert({"test-renderer", "dlna", device.value("friendly_name").toString(),
                        "Protocol fixture", false, true, device});
    }
};
} // namespace EchoMusic
namespace
{
QByteArray response(const QByteArray &body, const QByteArray &type = "text/xml")
{
    return "HTTP/1.1 200 OK\r\nContent-Type: " + type +
           "\r\nContent-Length: " + QByteArray::number(body.size()) +
           "\r\nConnection: close\r\n\r\n" + body;
}
QByteArray wave()
{
    QByteArray bytes;
    QDataStream stream(&bytes, QIODevice::WriteOnly);
    stream.setByteOrder(QDataStream::LittleEndian);
    constexpr quint32 data = 16000 * 2 * 10;
    stream.writeRawData("RIFF", 4);
    stream << quint32(36 + data);
    stream.writeRawData("WAVEfmt ", 8);
    stream << quint32(16) << quint16(1) << quint16(1) << quint32(16000) << quint32(32000)
           << quint16(2) << quint16(16);
    stream.writeRawData("data", 4);
    stream << data;
    bytes.append(QByteArray(data, '\0'));
    return bytes;
}
/// A UPnP protocol receiver, not a fabricated music-service response. Production
/// Rust fetches its XML and exchanges real SOAP; its media GET uses real TCP.
class Renderer : public QObject
{
public:
    QTcpServer server;
    QNetworkAccessManager reader;
    QString uri, state = "STOPPED", time = "00:00:00", didl;
    QStringList commands;
    QByteArray media;
    int volume = 40;
    bool rejectVolume = false;
    Renderer()
    {
        reader.setProxy(QNetworkProxy::NoProxy);
        connect(&server, &QTcpServer::newConnection, this, [this] {
            auto *peer = server.nextPendingConnection();
            connect(peer, &QTcpSocket::disconnected, peer, &QObject::deleteLater);
            connect(peer, &QTcpSocket::readyRead, peer, [this, peer] {
                auto bytes = peer->property("input").toByteArray() + peer->readAll();
                peer->setProperty("input", bytes);
                const auto end = bytes.indexOf("\r\n\r\n");
                if (end < 0 || peer->property("answered").toBool())
                    return;
                const auto lower = bytes.left(end).toLower();
                const auto lengthAt = lower.indexOf("content-length:");
                const auto length =
                    lengthAt < 0 ? 0
                                 : lower.mid(lengthAt + 15).split('\r').first().trimmed().toInt();
                if (bytes.size() < end + 4 + length)
                    return;
                peer->setProperty("answered", true);
                if (bytes.startsWith("GET /expired ")) {
                    peer->write(
                        "HTTP/1.1 403 Expired\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                } else if (bytes.startsWith("GET /device.xml ")) {
                    peer->write(response(
                        R"XML(<?xml version="1.0"?><root xmlns="urn:schemas-upnp-org:device-1-0"><specVersion><major>1</major><minor>0</minor></specVersion><device><deviceType>urn:schemas-upnp-org:device:MediaRenderer:1</deviceType><friendlyName>Qt protocol receiver</friendlyName><manufacturer>Fixture</manufacturer><modelName>Protocol</modelName><UDN>uuid:test-renderer</UDN><serviceList><service><serviceType>urn:schemas-upnp-org:service:AVTransport:1</serviceType><serviceId>urn:upnp-org:serviceId:AVTransport</serviceId><controlURL>/av</controlURL><eventSubURL>/events</eventSubURL><SCPDURL>/av.xml</SCPDURL></service><service><serviceType>urn:schemas-upnp-org:service:RenderingControl:1</serviceType><serviceId>urn:upnp-org:serviceId:RenderingControl</serviceId><controlURL>/rc</controlURL><eventSubURL>/events</eventSubURL><SCPDURL>/rc.xml</SCPDURL></service></serviceList></device></root>)XML"));
                } else {
                    const auto header = bytes.left(end).split('\n');
                    QByteArray soap;
                    for (const auto &line : header)
                        if (line.toLower().startsWith("soapaction:"))
                            soap = line.mid(11).trimmed().replace("\"", "");
                    const auto action = QString::fromUtf8(soap.mid(soap.indexOf('#') + 1));
                    const auto service = soap.left(soap.indexOf('#'));
                    commands.append(action);
                    QMap<QString, QString> args;
                    QXmlStreamReader xml(bytes.mid(end + 4, length));
                    while (!xml.atEnd()) {
                        xml.readNext();
                        if (xml.isStartElement() && QStringList{"CurrentURI", "CurrentURIMetaData",
                                                                "Target", "DesiredVolume"}
                                                        .contains(xml.name().toString())) {
                            const auto name = xml.name().toString();
                            args.insert(name, xml.readElementText());
                        }
                    }
                    QByteArray values;
                    if (action == "GetVolume")
                        values =
                            "<CurrentVolume>" + QByteArray::number(volume) + "</CurrentVolume>";
                    else if (action == "SetVolume") {
                        if (rejectVolume) {
                            peer->write("HTTP/1.1 500 Rejected\r\nContent-Length: 0\r\nConnection: "
                                        "close\r\n\r\n");
                            peer->disconnectFromHost();
                            return;
                        }
                        volume = args.value("DesiredVolume").toInt();
                    } else if (action == "SetAVTransportURI") {
                        uri = args.value("CurrentURI");
                        didl = args.value("CurrentURIMetaData");
                        time = "00:00:00";
                        state = "STOPPED";
                    } else if (action == "Play") {
                        state = "PLAYING";
                        QNetworkRequest request{QUrl(uri)};
                        request.setRawHeader("Range", "bytes=4-31");
                        auto *reply = reader.get(request);
                        connect(reply, &QNetworkReply::finished, reply, [this, reply] {
                            media = reply->readAll();
                            reply->deleteLater();
                        });
                    } else if (action == "Pause")
                        state = "PAUSED_PLAYBACK";
                    else if (action == "Stop")
                        state = "STOPPED";
                    else if (action == "Seek")
                        time = args.value("Target");
                    else if (action == "GetTransportInfo")
                        values =
                            "<CurrentTransportState>" + state.toUtf8() + "</CurrentTransportState>";
                    else if (action == "GetPositionInfo")
                        values = "<TrackDuration>00:00:10</TrackDuration><RelTime>" +
                                 time.toUtf8() + "</RelTime><TrackURI>" +
                                 uri.toHtmlEscaped().toUtf8() + "</TrackURI>";
                    peer->write(response(
                        "<s:Envelope "
                        "xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\"><s:Body><u:" +
                        action.toUtf8() + "Response xmlns:u=\"" + service + "\">" + values +
                        "</u:" + action.toUtf8() + "Response></s:Body></s:Envelope>"));
                }
                peer->disconnectFromHost();
            });
        });
    }
};
} // namespace
class CastMediaTest : public QObject
{
    Q_OBJECT
private slots:
    void queuedNativeDeliveryHonorsCancellationAndShutdown()
    {
        NativeBridge native;
        QSignalSpy closed(&native, &NativeBridge::closed);
        int delivered = 0;
        quint64 first = 0, second = 0;
        connect(&native, &NativeBridge::completed, this,
                [&](quint64 id, quint64, bool, const QByteArray &) {
                    QCOMPARE(QThread::currentThread(), qApp->thread());
                    QCOMPARE(id, first);
                    ++delivered;
                    // The second result may already be in the same GUI batch. Retiring
                    // its Qt ownership must suppress it even after native completion.
                    QVERIFY(native.cancel(second));
                    native.shutdown();
                });
        first = native.submit(NativeBridge::AirplayStatus, QJsonObject{}, 1);
        second = native.submit(NativeBridge::AirplayStatus, QJsonObject{}, 1);
        QVERIFY(first && second);
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 5000);
        QCoreApplication::sendPostedEvents();
        QCOMPARE(delivered, 1);
        QVERIFY(!native.hasPendingWork());
    }
    void nativeCompletionCanSynchronouslyRetireItsOwner()
    {
        for (int iteration = 0; iteration < 8; ++iteration) {
            auto native = std::make_unique<NativeBridge>();
            const QPointer<NativeBridge> guard(native.get());
            int delivered = 0;
            connect(native.get(), &NativeBridge::completed, this,
                    [&](quint64, quint64, bool, const QByteArray &) {
                        ++delivered;
                        native.reset();
                    });
            QVERIFY(native->submit(NativeBridge::AirplayStatus, QJsonObject{}, 1));
            QVERIFY(native->submit(NativeBridge::AirplayStatus, QJsonObject{}, 1));
            QTRY_VERIFY_WITH_TIMEOUT(!guard, 5000);
            QCoreApplication::sendPostedEvents();
            QCOMPARE(delivered, 1);
        }
    }
    void localMediaRangeAndHead_data()
    {
        QTest::addColumn<QByteArray>("method");
        QTest::addColumn<QByteArray>("range");
        QTest::addColumn<int>("status");
        QTest::addColumn<int>("first");
        QTest::addColumn<int>("count");
        QTest::newRow("whole") << QByteArray("GET") << QByteArray() << 200 << 0 << 1024;
        QTest::newRow("prefix") << QByteArray("GET") << QByteArray("bytes=0-31") << 206 << 0 << 32;
        QTest::newRow("suffix") << QByteArray("GET") << QByteArray("bytes=-31") << 206 << 993 << 31;
        QTest::newRow("open") << QByteArray("GET") << QByteArray("bytes=900-") << 206 << 900 << 124;
        QTest::newRow("clamp") << QByteArray("GET") << QByteArray("bytes=1000-9999") << 206 << 1000
                               << 24;
        QTest::newRow("invalid") << QByteArray("GET") << QByteArray("bytes=1024-") << 416 << 0 << 0;
        QTest::newRow("head") << QByteArray("HEAD") << QByteArray("bytes=10-19") << 206 << 0 << 0;
    }
    void localMediaRangeAndHead()
    {
        QFETCH(QByteArray, method);
        QFETCH(QByteArray, range);
        QFETCH(int, status);
        QFETCH(int, first);
        QFETCH(int, count);
        QTemporaryDir directory;
        const auto path = directory.filePath(QStringLiteral("中文.wav"));
        const QByteArray bytes(1024, 'x');
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(bytes), bytes.size());
        file.close();
        QNetworkAccessManager reader;
        reader.setProxy(QNetworkProxy::NoProxy);
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            new NetworkMediaConnection(
                server.nextPendingConnection(), reader,
                [&](const QString &token) {
                    return token == "registered" ? QUrl::fromLocalFile(path) : QUrl();
                },
                10000, &server);
        });
        QNetworkRequest request{
            QUrl(QString("http://127.0.0.1:%1/registered").arg(server.serverPort()))};
        if (!range.isEmpty())
            request.setRawHeader("Range", range);
        auto *reply = method == "HEAD" ? reader.head(request) : reader.get(request);
        QSignalSpy finished(reply, &QNetworkReply::finished);
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), status);
        QCOMPARE(reply->readAll(), bytes.mid(first, count));
        if (method == "HEAD")
            QCOMPARE(reply->rawHeader("Content-Length"), QByteArray("10"));
        if (status == 416)
            QCOMPARE(reply->rawHeader("Content-Range"), QByteArray("bytes */1024"));
    }
    void timeAndEndClassificationDoesNotAdvanceExternalOrExplicitStops()
    {
        QCOMPARE(DlnaSession::parseTime("01:02:03.5"), qint64(3723500));
        QCOMPARE(DlnaSession::parseTime("00:99:00"), qint64(-1));
        QCOMPARE(DlnaSession::formatTime(3723500), QString("01:02:03"));
        QVERIFY(DlnaSession::naturalEnd("STOPPED", "ours", "ours", 9000, 10000, false));
        QVERIFY(!DlnaSession::naturalEnd("STOPPED", "ours", "other", 9000, 10000, false));
        QVERIFY(!DlnaSession::naturalEnd("STOPPED", "ours", "ours", 9000, 10000, true));
        QVERIFY(!DlnaSession::naturalEnd("STOPPED", "ours", "ours", 4000, 10000, false));
        QVERIFY(!DlnaSession::naturalEnd("STOPPED", "ours", "ours", 9000, 0, false));
    }
    void playingRestartRequiresContinuousSamplesAfterLoadOrSeek()
    {
        QVERIFY(DlnaSession::naturalEnd("STOPPED", "ours", "", 9900, 10000, false));
        QVERIFY(DlnaSession::loopRestart(176000, 0, 180000, 10000));
        QVERIFY(DlnaSession::loopRestart(180000, 191000, 180000, 30000));
        QVERIFY(!DlnaSession::loopRestart(179000, 0, 180000, 9999));
        QVERIFY(!DlnaSession::loopRestart(130000, 0, 180000, 80000));
        QVERIFY(!DlnaSession::loopRestart(179000, 0, 0, 80000));
        QVERIFY(!DlnaSession::loopRestart(179000, -1, 180000, 80000));
        QVERIFY(!DlnaSession::loopRestart(179000, 50000, 180000, 80000));
        QVERIFY(!DlnaSession::loopRestart(16000, 7000, 20000, 20000));
        QVERIFY(!DlnaSession::loopRestart(20000, 8000, 20000, 20000));
    }
    void ignoredOriginRangesRemainBounded_data()
    {
        QTest::addColumn<QByteArray>("range");
        QTest::addColumn<int>("status");
        QTest::addColumn<int>("start");
        QTest::addColumn<int>("count");
        QTest::newRow("seek-relative") << QByteArray("bytes=42-51") << 206 << 42 << 10;
        QTest::newRow("late-prefix")
            << QByteArray("bytes=1800000-1800123") << 206 << 1800000 << 124;
        QTest::newRow("suffix") << QByteArray("bytes=-123") << 206 << 2097029 << 123;
        QTest::newRow("open") << QByteArray("bytes=2097000-") << 206 << 2097000 << 152;
        QTest::newRow("clamp") << QByteArray("bytes=2097000-9999999") << 206 << 2097000 << 152;
        QTest::newRow("unsatisfiable") << QByteArray("bytes=2097152-") << 416 << 0 << 0;
        QTest::newRow("empty-suffix") << QByteArray("bytes=-0") << 416 << 0 << 0;
        QTest::newRow("unsupported-multipart")
            << QByteArray("bytes=1-2,4-5") << 200 << 0 << 2097152;
    }
    void ignoredOriginRangesRemainBounded()
    {
        QFETCH(QByteArray, range);
        QFETCH(int, status);
        QFETCH(int, start);
        QFETCH(int, count);
        QByteArray bytes(2 * 1024 * 1024, Qt::Uninitialized);
        for (qsizetype i = 0; i < bytes.size(); ++i)
            bytes[i] = char(i % 251);
        const int base =
            QByteArray(QTest::currentDataTag()) == "seek-relative" ? bytes.size() / 2 : 0;
        const auto expected = bytes.mid(base);
        QTcpServer origin, relay;
        QVERIFY(origin.listen(QHostAddress::LocalHost));
        QVERIFY(relay.listen(QHostAddress::LocalHost));
        connect(&origin, &QTcpServer::newConnection, &origin, [&] {
            auto *peer = origin.nextPendingConnection();
            connect(peer, &QTcpSocket::disconnected, peer, &QObject::deleteLater);
            connect(peer, &QTcpSocket::readyRead, peer, [&, peer] {
                if (peer->property("answered").toBool())
                    return;
                const auto input = peer->property("input").toByteArray() + peer->readAll();
                peer->setProperty("input", input);
                if (!input.contains("\r\n\r\n"))
                    return;
                peer->setProperty("answered", true);
                const bool head = input.startsWith("HEAD ");
                peer->write("HTTP/1.1 200 OK\r\nContent-Type: audio/wav\r\nContent-Length: " +
                            QByteArray::number(bytes.size()) + "\r\nConnection: close\r\n\r\n");
                if (!head)
                    peer->write(bytes);
                peer->disconnectFromHost();
            });
        });
        QNetworkAccessManager reader;
        reader.setProxy(QNetworkProxy::NoProxy);
        connect(&relay, &QTcpServer::newConnection, &relay, [&] {
            auto *connection = new NetworkMediaConnection(
                relay.nextPendingConnection(), reader,
                [&](const QString &) {
                    return QUrl(QString("http://127.0.0.1:%1/media").arg(origin.serverPort()));
                },
                10000, &relay, {}, true);
            connection->setOffset(double(base) / bytes.size());
        });
        QNetworkRequest request{
            QUrl(QString("http://127.0.0.1:%1/registered").arg(relay.serverPort()))};
        request.setRawHeader("Range", range);
        auto *reply = reader.get(request);
        QSignalSpy done(reply, &QNetworkReply::finished);
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 10000);
        QCOMPARE(reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), status);
        QCOMPARE(reply->readAll(), expected.mid(start, count));
        if (status == 206) {
            QCOMPARE(reply->rawHeader("Content-Length"), QByteArray::number(count));
            QCOMPARE(reply->rawHeader("Content-Range"), "bytes " + QByteArray::number(start) + '-' +
                                                            QByteArray::number(start + count - 1) +
                                                            "/" +
                                                            QByteArray::number(expected.size()));
            auto *head = reader.head(request);
            QSignalSpy headDone(head, &QNetworkReply::finished);
            QTRY_COMPARE(headDone.size(), 1);
            QCOMPARE(head->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), 206);
            QCOMPARE(head->rawHeader("Content-Length"), QByteArray::number(count));
            QVERIFY(head->readAll().isEmpty());
        }
        // A stale If-Range validator requests the full representation. The
        // relay must not turn the origin's 200 into a partial response.
        request.setRawHeader("If-Range", "\"stale\"");
        auto *validated = reader.get(request);
        QSignalSpy validatedDone(validated, &QNetworkReply::finished);
        QTRY_COMPARE(validatedDone.size(), 1);
        QCOMPARE(validated->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), 200);
        QCOMPARE(validated->readAll(), expected);
    }
    void pluginOutputPreservesSignedCatalogLinks()
    {
        RemoteOutputSession output(nullptr);
        QList<QVariantMap> commands;
        output.start("provider", {{"id", "remote"}, {"direct", true}},
                     [&](const QVariantMap &command) { commands.append(command); });
        auto connected = commands.takeFirst();
        connected["event"] = "connected";
        QVERIFY(output.report("provider", connected));
        QSignalSpy failures(&output, &RemoteOutputSession::failed);
        PlaybackTrack track;
        track.durationMs = 30000;
        const QString http =
            "http://fs.youthandroid2.kugou.com:80/%7etrack.mp3?sign=a%2fb+z&x=1&x=2";
        for (const auto &url : QStringList{http, "https://cdn.kugou.com:443/a?token=ab%2Fcd",
                                           "http://fs.youthandroid2.kugou.com/test.mp3",
                                           "https://cdn.kugou.com/test.flac"}) {
            output.load(url, track, 1, true);
            QCOMPARE(commands.size(), 1);
            QCOMPARE(commands.takeFirst().value("url").toString(), url);
            QVERIFY(!output.seekable());
        }
        QCOMPARE(failures.count(), 0);
        output.load(http, track, 2, false);
        QCOMPARE(failures.count(), 1);
        for (const auto &url : {"http://fakekugou.com/a", "https://cdn.kugou.com.invalid/a",
                                "http://u:p@cdn.kugou.com/a", "https://cdn.kugou.com:80/a",
                                "http://cdn.kugou.com:443/a", "ftp://cdn.kugou.com/a",
                                "file:///tmp/audio.wav", "http://127.0.0.1/a"}) {
            const auto before = failures.count();
            output.load(url, track, 3, true);
            QCOMPARE(failures.count(), before + 1);
            QVERIFY(commands.isEmpty());
        }
        output.close();
    }
    void pluginOutputInterpolatesBetweenReports()
    {
        RemoteOutputSession output(nullptr);
        QList<QVariantMap> commands;
        output.start("provider", {{"id", "remote"}, {"direct", true}},
                     [&](const QVariantMap &command) { commands.append(command); });
        const auto report = [&](const QString &kind, bool playing, qint64 ms) {
            auto event = commands.last();
            event.insert("event", kind);
            event.insert("playing", playing);
            event.insert("positionMs", ms);
            return output.report("provider", event);
        };
        QVERIFY(report("connected", false, 0));
        PlaybackTrack track;
        track.durationMs = 30000;
        output.load("https://cdn.kugou.com/test.mp3", track, 1, true);
        QVERIFY(report("ready", false, 0));
        output.transport("play");
        QList<qint64> times;
        int ended = 0;
        connect(&output, &RemoteOutputSession::outputEvent, this, [&](const QJsonObject &event) {
            if (event.value("event") == "time-update")
                times.append(qRound64(event.value("time").toDouble() * 1000));
            if (event.value("event") == "playback-end")
                ++ended;
        });
        const auto count = commands.size();
        QVERIFY(report("state", true, 1000));
        QTRY_VERIFY_WITH_TIMEOUT(times.size() >= 4, 1800);
        QVERIFY(times.last() > 1500);
        const auto before = times.last();
        QVERIFY(report("state", true, before - 200));
        QVERIFY(times.last() >= before);
        QTRY_VERIFY_WITH_TIMEOUT(times.last() > before, 1000);
        QCOMPARE(commands.size(), count);
        QVERIFY(report("state", true, before - 200));
        const auto frozen = times.size();
        QTest::qWait(400);
        QCOMPARE(times.size(), frozen);
        QVERIFY(report("state", true, 4000));
        QTRY_VERIFY_WITH_TIMEOUT(times.last() > 4000, 1000);
        output.transport("pause");
        const auto paused = times.size();
        QTest::qWait(400);
        QCOMPARE(times.size(), paused);
        QVERIFY(report("state", false, 4500));
        QCOMPARE(times.last(), 4500);
        output.transport("play");
        QVERIFY(report("state", true, 29950));
        QTRY_COMPARE(times.last(), 30000);
        QCOMPARE(ended, 0);
        QVERIFY(report("ended", false, 30000));
        QCOMPARE(ended, 1);
        output.close();
    }
    void pluginOutputStopsProjectingWhenReportsGoSilent()
    {
        RemoteOutputSession output(nullptr);
        QVariantMap command;
        output.start("provider", {{"id", "remote"}, {"direct", true}},
                     [&](const QVariantMap &v) { command = v; });
        command["event"] = "connected";
        QVERIFY(output.report("provider", command));
        PlaybackTrack track;
        track.durationMs = 30000;
        output.load("https://cdn.kugou.com/test.mp3", track, 1, true);
        command["event"] = "ready";
        QVERIFY(output.report("provider", command));
        command["event"] = "state";
        command["playing"] = true;
        command["positionMs"] = 1000;
        QSignalSpy events(&output, &RemoteOutputSession::outputEvent);
        QVERIFY(output.report("provider", command));
        QTest::qWait(5350);
        QVERIFY(events.size() > 4);
        QVERIFY(events.last().first().toJsonObject().value("time").toDouble() <= 6.);
        const auto held = events.size();
        QTest::qWait(400);
        QCOMPARE(events.size(), held);
        command["positionMs"] = 9000;
        QVERIFY(output.report("provider", command));
        const auto resumed = events.size();
        QTRY_VERIFY_WITH_TIMEOUT(events.size() > resumed, 1000);
        output.load("https://cdn.kugou.com/next.mp3", track, 2, true);
        const auto next = events.size();
        QTest::qWait(400);
        QCOMPARE(events.size(), next);
        output.close();
    }
    void remoteHandoffReleasesLocalOutput_data()
    {
        QTest::addColumn<bool>("paused");
        QTest::newRow("playing") << false;
        QTest::newRow("paused") << true;
    }
    void remoteHandoffReleasesLocalOutput()
    {
        QFETCH(bool, paused);
        QTemporaryDir dir;
        QFile file(dir.filePath("track.wav"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        const auto bytes = wave();
        QCOMPARE(file.write(bytes), bytes.size());
        file.close();
        SettingsStore prefs(dir.filePath("settings.ini"));
        ApiClient api(DeviceIdentity::temporary());
        NetworkPreferences network(prefs, api);
        QString state;
        QVariantMap handshake;
        PlaybackService player(api, prefs, nullptr, dir.filePath("player.sqlite"), &network);
        auto *cast = player.cast();
        cast->setEnabled(true);
        QVERIFY(cast->publishDevices(
            "provider",
            {QVariantMap{
                {"id", "one"}, {"title", "Speaker"}, {"address", "127.0.0.1"}, {"seek", "relay"}}},
            [&](const QVariantMap &command) {
                if (command.value("action") == "connect")
                    handshake = command;
            }));
        connect(&PlaybackServiceTestAccess::engine(player), &AudioEngine::eventReceived, &player,
                [&](const QJsonObject &event) {
                    if (event.value("event") == "core-state-change")
                        state = event.value("core_state").toString();
                });
        PlaybackTrack track;
        track.id = "local";
        track.title = "Local";
        track.localPath = file.fileName();
        track.durationMs = 10000;
        player.playTracks({track}, 0, "Local", "output:local");
        QTRY_VERIFY_WITH_TIMEOUT(player.playing() && player.positionMs() > 200, 10000);
        if (paused) {
            player.pause();
            QTRY_COMPARE(state, "paused");
            QTRY_VERIFY(!player.playing());
        }
        cast->connectTarget(cast->index(0).data(CastService::Id).toString());
        QVERIFY(!handshake.isEmpty());
        QVERIFY(!cast->remoteMedia());
        QCOMPARE(player.playing(), !paused);
        const auto position = player.positionMs();
        handshake["event"] = "connected";
        QVERIFY(cast->reportOutput("provider", handshake));
        QVERIFY(cast->remoteMedia());
        // The native engine must retire the session, not wait for the 3s idle timer.
        QTRY_COMPARE_WITH_TIMEOUT(state, "idle", 1500);
        QVERIFY(cast->remoteMedia());
        QCOMPARE(player.title(), "Local");
        QCOMPARE(player.positionMs(), position);
        cast->useLocal();
        QTRY_VERIFY_WITH_TIMEOUT(!player.loading() && player.playing() == !paused, 10000);
        QTRY_VERIFY(player.positionMs() >= position - 100);
        QSignalSpy closed(&player, &PlaybackService::closed);
        player.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void pluginOutputRelayQueueAndWithdrawal_data()
    {
        QTest::addColumn<bool>("direct");
        QTest::newRow("relay") << false;
        QTest::newRow("direct-with-local-fallback") << true;
    }
    void pluginOutputRelayQueueAndWithdrawal()
    {
        QFETCH(bool, direct);
        QTemporaryDir dir;
        auto bytes = wave();
        bytes.replace(bytes.size() / 2, 4, "TEST");
        QFile file(dir.filePath("track.wav"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(bytes), bytes.size());
        file.close();
        SettingsStore prefs(dir.filePath("settings.ini"));
        ApiClient api(DeviceIdentity::temporary());
        NetworkPreferences network(prefs, api);
        PlaybackService player(api, prefs, nullptr, dir.filePath("player.sqlite"), &network);
        auto *cast = player.cast();
        player.setVolume(64);
        cast->setEnabled(true);
        QVariantMap row{{"id", "one"},      {"title", "Speaker"},
                        {"direct", direct}, {"address", "127.0.0.1"},
                        {"seek", "relay"},  {"maxQuality", 1}};
        QList<QVariantMap> commands;
        const auto send = [&](const QVariantMap &command) { commands.append(command); };
        QVERIFY(!cast->publishDevices("provider", {row, row}, send));
        for (const auto &invalid :
             QVariantList{"mp3", QVariantList{}, QVariantList{12}, QVariantList{".mp3"},
                          QVariantList{"audio/mpeg"}, QVariantList(33, "mp3")}) {
            row["audioFormats"] = invalid;
            QVERIFY(!cast->publishDevices("provider", {row}, send));
        }
        row["audioFormats"] = QStringList{" MP3 ", "mp3"};
        QVERIFY(cast->publishDevices("provider", {row}, send));
        QCOMPARE(cast->deviceCount(), 1);
        QCOMPARE(cast->qualityLimit(), 6);
        QVERIFY(cast->audioFormats().isEmpty());
        player.setQuality("hi_res");
        QCOMPARE(PlaybackServiceTestAccess::requestedQuality(player), 3);
        QCOMPARE(cast->index(0).data(CastService::SourceLabel).toString(), QStringLiteral("插件"));
        row["sourceLabel"] = "  Home   audio ";
        row["sourceColor"] = "invalid";
        QVERIFY(cast->publishDevices("provider", {row}, send));
        QCOMPARE(cast->index(0).data(CastService::SourceLabel).toString(), QString("Home audio"));
        QVERIFY(cast->index(0).data(CastService::SourceColor).toString().isEmpty());
        cast->connectTarget(cast->index(0).data(CastService::Id).toString());
        const auto last = [&](const QString &name) {
            for (auto it = commands.crbegin(); it != commands.crend(); ++it)
                if (it->value("action") == name)
                    return *it;
            return QVariantMap{};
        };
        const auto report = [&](const QString &action, const QString &kind,
                                QVariantMap fields = QVariantMap{}) {
            auto event = last(action);
            event["event"] = kind;
            event.insert(fields);
            return cast->reportOutput("provider", event);
        };
        QVERIFY(cast->busy());
        QCOMPARE(cast->qualityLimit(), 6);
        QVERIFY(cast->audioFormats().isEmpty());
        player.setQuality("flac");
        QCOMPARE(PlaybackServiceTestAccess::requestedQuality(player), 2);
        QVERIFY(report("connect", "connected", {{"volume", 31}}));
        QVERIFY(cast->remoteMedia());
        QCOMPARE(player.volume(), 31.);
        QCOMPARE(cast->activeSourceLabel(), QString("Home audio"));
        row["sourceLabel"] = "Speaker";
        row["sourceColor"] = "#aabbcc";
        QVERIFY(cast->publishDevices("provider", {row}, send));
        QCOMPARE(cast->activeSourceLabel(), QString("Speaker"));
        QCOMPARE(cast->index(0).data(CastService::SourceColor).toString(), QString("#aabbcc"));
        QVERIFY(cast->remoteMedia());
        QCOMPARE(cast->qualityLimit(), 1);
        QCOMPARE(cast->audioFormats(), QStringList{"mp3"});
        QCOMPARE(PlaybackServiceTestAccess::requestedQuality(player), 1);
        QCOMPARE(player.quality(), QString("flac"));
        QCOMPARE(cast->prefersDirect(), direct);
        const auto before = commands.size();
        row["maxQuality"] = 0;
        QVERIFY(cast->publishDevices("provider", {row}, send));
        QVERIFY(cast->remoteMedia());
        QCOMPARE(cast->qualityLimit(), 0);
        QCOMPARE(PlaybackServiceTestAccess::requestedQuality(player), 0);
        player.setQuality("higher");
        QCOMPARE(player.preferences()->defaultQuality(), QString("flac"));
        QCOMPARE(prefs.value("playback/defaultQuality").toString(), QString("flac"));
        row["maxQuality"] = 2;
        row["audioFormats"] = QStringList{"mp3", "flac"};
        QVERIFY(cast->publishDevices("provider", {row}, send));
        QCOMPARE(cast->audioFormats(), QStringList({"mp3", "flac"}));
        QCOMPARE(PlaybackServiceTestAccess::requestedQuality(player), 2);
        player.preferences()->setDefaultQuality("hi_res");
        QCOMPARE(player.quality(), QString("hi_res"));
        QCOMPARE(PlaybackServiceTestAccess::requestedQuality(player), 2);
        player.setQuality("flac");
        QCOMPARE(player.quality(), QString("flac"));
        row["maxQuality"] = 0;
        QVERIFY(cast->publishDevices("provider", {row}, send));
        QCOMPARE(commands.size(), before);
        if (direct) {
            const QString signedUrl = "http://fs.youthandroid2.kugou.com/a.mp3?sign=a%2fb";
            PlaybackSourceRequestTestAccess::catalog(player, signedUrl);
            QTRY_VERIFY(!last("load").isEmpty());
            QCOMPARE(last("load").value("url").toString(), signedUrl);
            QVERIFY(!cast->remoteSeekable());
            commands.clear();
        }
        PlaybackTrack a;
        a.id = "a";
        a.title = "first";
        a.localPath = file.fileName();
        a.durationMs = 10000;
        auto b = a;
        b.id = "b";
        b.title = "second";
        b.localPath = dir.filePath("other.wav");
        QVERIFY(QFile::copy(a.localPath, b.localPath));
        player.playTracks({a, b}, 0, "Output", "output:test");
        QTRY_VERIFY_WITH_TIMEOUT(!last("load").isEmpty(), 10000);
        const auto initial = last("load");
        QVERIFY(cast->remoteSeekable());
        QVERIFY(!initial.value("url").toString().contains(file.fileName()));
        QVERIFY(!cast->reportOutput("other", initial));
        QVERIFY(report("load", "ready"));
        QTRY_VERIFY(!last("play").isEmpty());
        QVERIFY(report("play", "state", {{"playing", true}, {"positionMs", 1200}}));
        QTRY_VERIFY(player.playing());
        const auto whilePlaying = commands.size();
        row["maxQuality"] = 1;
        row.remove("audioFormats");
        QVERIFY(cast->publishDevices("provider", {row}, send));
        QVERIFY(cast->audioFormats().isEmpty());
        QCOMPARE(PlaybackServiceTestAccess::requestedQuality(player), 1);
        QCOMPARE(commands.size(), whilePlaying);
        QVERIFY(player.playing());
        player.pause();
        QVERIFY(report("pause", "state", {{"playing", false}}));
        QTRY_VERIFY(!player.playing());
        player.seek(5000);
        QTRY_VERIFY(!last("seek").isEmpty());
        QVERIFY(!report("load", "ended"));
        QNetworkAccessManager reader;
        reader.setProxy(QNetworkProxy::NoProxy);
        QNetworkRequest range(QUrl(last("seek").value("url").toString()));
        range.setRawHeader("Range", "bytes=0-3");
        auto *reply = reader.get(range);
        QTRY_VERIFY(reply->isFinished());
        QCOMPARE(reply->readAll(), QByteArray("TEST"));
        auto *old = reader.get(QNetworkRequest(QUrl(initial.value("url").toString())));
        QTRY_VERIFY(old->isFinished());
        QVERIFY(old->error() != QNetworkReply::NoError);
        QVERIFY(report("seek", "seeked", {{"positionMs", 5000}}));
        player.play();
        QVERIFY(report("play", "state", {{"playing", true}, {"positionMs", 5300}}));
        player.setVolume(49);
        QTRY_COMPARE(last("volume").value("volume").toInt(), 49);
        QVERIFY(report("volume", "volume", {{"volume", 49}}));
        QVERIFY(report("play", "ended"));
        QVERIFY(!report("play", "ended"));
        QTRY_COMPARE(player.queue()->currentIndex(), 1);
        QTRY_VERIFY(last("load").value("generation") != initial.value("generation"));
        QVERIFY(report("load", "ready"));
        QVERIFY(report("play", "state", {{"playing", true}, {"positionMs", 3000}}));
        cast->withdrawDevices("provider");
        QVERIFY(!cast->remote());
        QCOMPARE(cast->qualityLimit(), 6);
        QVERIFY(cast->audioFormats().isEmpty());
        QCOMPARE(PlaybackServiceTestAccess::requestedQuality(player), 2);
        QCOMPARE(prefs.value("playback/defaultQuality").toString(), QString("flac"));
        QCOMPARE(cast->deviceCount(), 0);
        QVERIFY(!last("disconnect").isEmpty());
        QVERIFY(!report("play", "ended"));
        QTRY_VERIFY_WITH_TIMEOUT(player.playing() && !player.loading(), 15000);
        QCOMPARE(player.volume(), 64.);
        QCOMPARE(player.title(), QString("second"));
        QSignalSpy closed(&player, &PlaybackService::closed);
        player.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void nativeSoapMediaRangePlaybackQueueAndLocalHandoff()
    {
        QTemporaryDir directory;
        const auto bytes = wave();
        for (const auto &name : {"a.wav", "b.wav"}) {
            QFile file(directory.filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(bytes), bytes.size());
        }
        EchoMusic::SettingsStore preferences(directory.filePath("settings.ini"));
        ApiClient api(DeviceIdentity::temporary());
        NetworkPreferences network(preferences, api);
        PlaybackService playback(api, preferences, nullptr, directory.filePath("playback.sqlite"),
                                 &network);
        auto *cast = playback.cast();
        playback.setVolume(65);
        auto &native = CastServiceTestAccess::native(*cast);
        Renderer renderer;
        QVERIFY(renderer.server.listen(QHostAddress::LocalHost));
        QSignalSpy nativeReplies(&native, &NativeBridge::completed);
        const auto location =
            QString("http://127.0.0.1:%1/device.xml").arg(renderer.server.serverPort());
        const auto request = native.submit(NativeBridge::UpnpDevice, location, 1);
        QVERIFY(request);
        QTRY_VERIFY_WITH_TIMEOUT(!nativeReplies.isEmpty(), 10000);
        const auto result = nativeReplies.takeFirst();
        QVERIFY2(result[2].toBool(), result[3].toByteArray().constData());
        const auto device = QJsonDocument::fromJson(result[3].toByteArray()).object();
        CastServiceTestAccess::add(*cast, device);
        cast->setEnabled(true);
        PlaybackTrack first;
        first.id = "a";
        first.title = "First";
        first.artist = "Singer & More";
        first.localPath = directory.filePath("a.wav");
        first.durationMs = 10000;
        PlaybackTrack second = first;
        second.id = "b";
        second.title = "Second";
        second.localPath = directory.filePath("b.wav");
        playback.playTracks({first, second}, 0, "Protocol queue", "dlna-fixture");
        QTRY_VERIFY_WITH_TIMEOUT(playback.playing() && !playback.loading(), 15000);
        QSignalSpy engineEvents(&PlaybackServiceTestAccess::engine(playback),
                                &AudioEngine::eventReceived);
        cast->connectTarget("test-renderer");
        QTRY_VERIFY_WITH_TIMEOUT(cast->remoteMedia(), 10000);
        const auto stopped = [&] {
            for (const auto &args : engineEvents) {
                const auto event = args.first().toJsonObject();
                if (event["event"] == "core-state-change" && event["core_state"] == "idle")
                    return true;
            }
            return false;
        };
        QTRY_VERIFY_WITH_TIMEOUT(stopped(), 1500);
        QCOMPARE(playback.volume(), 40.);
        QCOMPARE(preferences.value("playback/volume").toDouble(), 65.);
        QTRY_VERIFY_WITH_TIMEOUT(playback.playing() && !playback.loading(), 15000);
        QTRY_COMPARE(renderer.media, bytes.mid(4, 28));
        QVERIFY(renderer.didl.contains("Singer &amp; More"));
        const auto volumeKey =
            "cast/volumes/" +
            QString::fromLatin1(
                QByteArray("test-renderer").toBase64(QByteArray::Base64UrlEncoding));
        const auto priorCommands = renderer.commands.count("SetVolume");
        for (int value = 41; value <= 90; ++value)
            playback.setVolume(value);
        QTRY_COMPARE(renderer.volume, 90);
        QTRY_COMPARE(preferences.value(volumeKey).toInt(), 90);
        QVERIFY(renderer.commands.count("SetVolume") - priorCommands <= 2);
        renderer.rejectVolume = true;
        playback.setVolume(80);
        QTRY_COMPARE(playback.volume(), 90.);
        QCOMPARE(preferences.value(volumeKey).toInt(), 90);
        renderer.rejectVolume = false;
        playback.pause();
        QTRY_VERIFY(!playback.playing());
        playback.play();
        QTRY_VERIFY(playback.playing());
        playback.seek(4500);
        QTRY_VERIFY(playback.positionMs() >= 4000);
        renderer.time = "00:00:10";
        renderer.state = "STOPPED";
        QTRY_VERIFY_WITH_TIMEOUT(playback.title() == "Second" && playback.playing(), 8000);
        QCOMPARE(playback.queue()->currentIndex(), 1);
        // Keep PLAYING through EOF as on a repeating one-item renderer.
        playback.playIndex(0);
        QTRY_VERIFY(playback.title() == "First" && playback.playing());
        QTest::qWait(10000); // real load protection interval
        renderer.time = "00:00:10";
        QTRY_VERIFY(playback.positionMs() >= 10000);
        QCOMPARE(playback.title(), QString("First"));
        renderer.time = "00:00:00";
        QTRY_VERIFY_WITH_TIMEOUT(playback.title() == "Second" && playback.playing(), 5000);
        QCOMPARE(playback.queue()->currentIndex(), 1);
        // An external renderer taking a new URI must never advance our queue.
        const auto ownedUri = renderer.uri;
        renderer.uri = "http://external.invalid/other";
        QTRY_VERIFY_WITH_TIMEOUT(cast->errorMessage().contains(QStringLiteral("接管")), 4000);
        QCOMPARE(playback.queue()->currentIndex(), 1);
        renderer.uri = ownedUri;
        playback.playIndex(0);
        QTRY_VERIFY(playback.playing() && playback.title() == "First");
        playback.seek(3500);
        QTRY_VERIFY(playback.positionMs() >= 3000);
        playback.setVolume(55);
        QTRY_COMPARE(renderer.volume, 55);
        QCOMPARE(preferences.value("playback/volume").toDouble(), 65.);
        const QUrl revoked(renderer.uri);
        auto unknown = revoked;
        unknown.setPath("/not-registered");
        auto *unknownReply = renderer.reader.get(QNetworkRequest(unknown));
        QSignalSpy unknownDone(unknownReply, &QNetworkReply::finished);
        QTRY_COMPARE(unknownDone.size(), 1);
        QCOMPARE(unknownReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt(), 404);
        cast->useLocal();
        QTRY_VERIFY_WITH_TIMEOUT(!cast->remote(), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(playback.playing() && !playback.loading(), 15000);
        QVERIFY(playback.positionMs() >= 3000);
        QCOMPARE(playback.volume(), 65.);
        QVERIFY(renderer.commands.contains("Stop"));
        auto *revokedReply = renderer.reader.get(QNetworkRequest(revoked));
        QSignalSpy revokedDone(revokedReply, &QNetworkReply::finished);
        QTRY_COMPARE(revokedDone.size(), 1);
        QVERIFY(revokedReply->error() != QNetworkReply::NoError);
        QSignalSpy closed(&playback, &PlaybackService::closed);
        playback.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 15000);
        api.shutdown();
    }
    void expiredRemoteMediaUsesOneCurrentResourceNotification()
    {
        QTemporaryDir directory;
        EchoMusic::SettingsStore settings(directory.filePath("preferences.ini"));
        ApiClient api(DeviceIdentity::temporary());
        NetworkPreferences network(settings, api);
        NativeBridge native;
        DlnaSession session(native);
        session.setNetwork(&network);
        Renderer renderer;
        QVERIFY(renderer.server.listen(QHostAddress::LocalHost));
        const auto root = QString("http://127.0.0.1:%1").arg(renderer.server.serverPort());
        QSignalSpy replies(&native, &NativeBridge::completed);
        QVERIFY(native.submit(NativeBridge::UpnpDevice, root + "/device.xml", 1));
        QTRY_VERIFY_WITH_TIMEOUT(!replies.isEmpty(), 10000);
        QVERIFY2(replies.first()[2].toBool(), replies.first()[3].toByteArray().constData());
        QSignalSpy connected(&session, &DlnaSession::connected);
        session.connectDevice(QJsonDocument::fromJson(replies.first()[3].toByteArray()).object());
        QTRY_COMPARE(connected.size(), 1);
        QSignalSpy expired(&session, &DlnaSession::sourceExpired);
        connect(&session, &DlnaSession::outputEvent, &session,
                [&session](const QJsonObject &event) {
                    if (event.value("event") == "file-loaded")
                        session.play();
                });
        PlaybackTrack track;
        track.title = "Expiring source";
        track.durationMs = 10000;
        session.load(root + "/expired", track, 1);
        QTRY_COMPARE_WITH_TIMEOUT(expired.size(), 1, 10000);
        network.mediaRequestRejected("not-current", 403);
        network.mediaRequestRejected(QUrl(renderer.uri).path().mid(1), 403);
        QCOMPARE(expired.size(), 1);
        bool drained = false;
        session.shutdown([&] { drained = true; });
        QTRY_VERIFY(drained);
        QSignalSpy closed(&native, &NativeBridge::closed);
        native.shutdown();
        QTRY_COMPARE_WITH_TIMEOUT(closed.size(), 1, 10000);
        api.shutdown();
    }
};
int main(int argc, char **argv)
{
    initializeNetworkEnvironment();
    QGuiApplication app(argc, argv);
    QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy);
    CastMediaTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "CastMediaTest.moc"
