#pragma once
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QScopeGuard>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QSslKey>
#include <QSslServer>
#include <QSslSocket>
#include <QTcpServer>
#include <QTcpSocket>
#include <QtEndian>
#include <QtTest>

namespace
{
void append16(QByteArray &bytes, quint16 value)
{
    bytes.append(char(value >> 8));
    bytes.append(char(value));
}
QByteArray answer(const QByteArray &question, int rcode = 0, quint32 ttl = 60, bool empty = false)
{
    auto response = question;
    response[2] = char(0x81);
    response[3] = char(0x80 | rcode);
    response[7] = char(rcode || empty ? 0 : 1);
    if (rcode || empty)
        return response;
    response.append(QByteArray::fromHex("c00c"));
    const auto type = qFromBigEndian<quint16>(question.constData() + question.size() - 4);
    append16(response, type);
    append16(response, 1);
    for (int shift = 24; shift >= 0; shift -= 8)
        response.append(char(ttl >> shift));
    append16(response, type == 1 ? 4 : 16);
    response.append(type == 1 ? QByteArray::fromHex("7f000001")
                              : QByteArray::fromHex("00000000000000000000000000000001"));
    return response;
}
class LocalDoh final : public QObject
{
public:
    QSslServer server;
    int requests = 0;
    bool hold = false;
    std::function<QByteArray(QByteArray)> respond = [](const auto &q) { return answer(q); };
    bool start()
    {
        QFile cert(QFINDTESTDATA("../fixtures/network/proxy-test-cert.pem"));
        QFile key(QFINDTESTDATA("../fixtures/network/proxy-test-key.pem"));
        if (!cert.open(QIODevice::ReadOnly) || !key.open(QIODevice::ReadOnly))
            return false;
        auto ssl = QSslConfiguration::defaultConfiguration();
        ssl.setLocalCertificate(QSslCertificate(cert.readAll()));
        ssl.setPrivateKey(QSslKey(key.readAll(), QSsl::Rsa));
        ssl.setPeerVerifyMode(QSslSocket::VerifyNone);
        server.setSslConfiguration(ssl);
        server.setProxy(QNetworkProxy::NoProxy);
        connect(&server, &QTcpServer::pendingConnectionAvailable, this, [this] {
            while (server.hasPendingConnections()) {
                auto *socket = server.nextPendingConnection();
                socket->setParent(this);
                auto bytes = std::make_shared<QByteArray>();
                auto served = std::make_shared<bool>(false);
                const auto read = [this, socket, bytes, served] {
                    if (*served)
                        return;
                    bytes->append(socket->readAll());
                    const auto end = bytes->indexOf("\r\n\r\n");
                    if (end < 0)
                        return;
                    const QRegularExpression contentLength(
                        "Content-Length: (\\d+)", QRegularExpression::CaseInsensitiveOption);
                    const auto match = contentLength.match(QString::fromLatin1(bytes->left(end)));
                    const auto length = match.captured(1).toInt();
                    if (bytes->size() < end + 4 + length)
                        return;
                    *served = true;
                    ++requests;
                    if (hold)
                        return;
                    const auto body = respond(bytes->mid(end + 4, length));
                    socket->write("HTTP/1.1 200 OK\r\nContent-Type: "
                                  "application/dns-message\r\nContent-Length: " +
                                  QByteArray::number(body.size()) +
                                  "\r\nConnection: close\r\n\r\n" + body);
                    socket->disconnectFromHost();
                };
                connect(socket, &QTcpSocket::readyRead, socket, read);
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                read();
            }
        });
        return server.listen(QHostAddress::LocalHost);
    }
    QUrl url() const
    {
        return QUrl(QString("https://127.0.0.1:%1/dns-query").arg(server.serverPort()));
    }
};
void trustTestAuthority()
{
    QFile ca(QFINDTESTDATA("../fixtures/network/proxy-test-ca.pem"));
    if (ca.open(QIODevice::ReadOnly)) {
        auto ssl = QSslConfiguration::defaultConfiguration();
        ssl.addCaCertificate(QSslCertificate(ca.readAll()));
        QSslConfiguration::setDefaultConfiguration(ssl);
    }
}
} // namespace
