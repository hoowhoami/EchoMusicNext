#pragma once
#include <QByteArray>
#include <QHostAddress>
#include <QList>
#include <QString>

namespace EchoMusic::DohProtocol
{
inline constexpr quint16 Https = 65;
struct Answer
{
    QList<QHostAddress> addresses;
    quint32 ttlSeconds = 0;
    QString error;
    QByteArray echConfig = {};
    QString echProvider = {};
    bool fromCache = false;
};
QString normalizedHost(QString host);
QByteArray query(const QString &host, quint16 type, quint16 id);
/// RFC 8484 wire response: bind transaction, question, RR owner and CNAME chain.
/// Only valid NXDOMAIN/NODATA are empty successes; malformed/failed replies are errors.
Answer parse(const QByteArray &bytes, const QByteArray &question);
} // namespace EchoMusic::DohProtocol
