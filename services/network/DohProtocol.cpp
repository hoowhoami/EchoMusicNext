#include "DohProtocol.h"
#include <QSet>
#include <QUrl>
#include <QtEndian>
#include <algorithm>
#include <limits>

namespace EchoMusic::DohProtocol
{
namespace
{
quint16 u16(const QByteArray &bytes, qsizetype at)
{
    return qFromBigEndian<quint16>(bytes.constData() + at);
}
quint32 u32(const QByteArray &bytes, qsizetype at)
{
    return qFromBigEndian<quint32>(bytes.constData() + at);
}
void append16(QByteArray &bytes, quint16 value)
{
    bytes.append(char(value >> 8));
    bytes.append(char(value));
}
bool readName(const QByteArray &bytes, qsizetype &offset, QByteArray &name, bool compression = true)
{
    auto cursor = offset;
    bool jumped = false;
    QSet<qsizetype> visited;
    while (cursor < bytes.size()) {
        if (visited.contains(cursor) || visited.size() >= 128)
            return false;
        visited.insert(cursor);
        const auto size = quint8(bytes[cursor++]);
        if ((size & 0xc0) == 0xc0) {
            if (!compression || cursor >= bytes.size())
                return false;
            const auto target = qsizetype(((size & 0x3f) << 8) | quint8(bytes[cursor++]));
            if (target >= cursor - 2)
                return false;
            if (!jumped)
                offset = cursor;
            jumped = true;
            cursor = target;
        } else {
            if ((size & 0xc0) || cursor + size > bytes.size())
                return false;
            if (!size) {
                if (!jumped)
                    offset = cursor;
                return name.size() <= 253;
            }
            if (!name.isEmpty())
                name.append('.');
            name.append(bytes.mid(cursor, size).toLower());
            if (name.size() > 253)
                return false;
            cursor += size;
        }
    }
    return false;
}
// RFC 9460/9848: use only ServiceMode bindings for this origin on port 443.
// Never treat hints or an alternate target as permission to change the route.
bool readService(const QByteArray &bytes, qsizetype at, qsizetype end, const QByteArray &owner,
                 quint16 &priority, QByteArray &config)
{
    if (end - at < 3)
        return false;
    priority = u16(bytes, at);
    at += 2;
    QByteArray target;
    if (!readName(bytes, at, target, false) || at > end)
        return false;
    bool usable = priority && (target.isEmpty() || target == owner);
    bool http11 = false;
    int last = -1;
    QSet<quint16> keys, mandatory;
    while (at < end) {
        if (end - at < 4)
            return false;
        const auto key = u16(bytes, at);
        const auto size = u16(bytes, at + 2);
        at += 4;
        if (key <= last || key == 65535 || at + size > end)
            return false;
        last = key;
        keys.insert(key);
        switch (key) {
        case 0: { // mandatory
            if (!size || size % 2)
                return false;
            quint16 previous = 0;
            for (auto pos = at; pos < at + size; pos += 2) {
                const auto required = u16(bytes, pos);
                if (required <= previous)
                    return false;
                previous = required;
                mandatory.insert(required);
                if (required > 3 && required != 5)
                    usable = false;
            }
            break;
        }
        case 1: { // alpn
            if (!size)
                return false;
            for (auto pos = at; pos < at + size;) {
                const auto length = quint8(bytes[pos++]);
                if (!length || pos + length > at + size)
                    return false;
                http11 |= QByteArrayView(bytes).sliced(pos, length) == "http/1.1";
                pos += length;
            }
            break;
        }
        case 2: // no-default-alpn
            if (size || !keys.contains(1))
                return false;
            usable &= http11;
            break;
        case 3:
            if (size != 2)
                return false;
            usable &= u16(bytes, at) == 443;
            break;
        case 5: // ech: retain the length-prefixed ECHConfigList for rustls.
            if (size < 6 || u16(bytes, at) != size - 2)
                return false;
            for (auto pos = at + 2; pos < at + size;) {
                if (pos + 4 > at + size)
                    return false;
                pos += 4 + u16(bytes, pos + 2);
                if (pos > at + size)
                    return false;
            }
            config = bytes.mid(at, size);
            break;
        }
        at += size;
    }
    if (!keys.contains(mandatory))
        return false;
    if (!usable)
        config.clear();
    return true;
}
} // namespace
QString normalizedHost(QString host)
{
    host = host.trimmed();
    if (host.startsWith('[') && host.endsWith(']'))
        host = host.mid(1, host.size() - 2);
    QHostAddress literal(host);
    if (!literal.isNull())
        return literal.toString();
    if (host.endsWith('.'))
        host.chop(1);
    return QString::fromLatin1(QUrl::toAce(host).toLower());
}
QByteArray query(const QString &host, quint16 type, quint16 id)
{
    const auto name = normalizedHost(host).toLatin1();
    if (name.isEmpty() || name.size() > 253 || (type != 1 && type != 28 && type != Https))
        return {};
    QByteArray bytes;
    append16(bytes, id);
    append16(bytes, 0x0100);
    append16(bytes, 1);
    bytes.append(6, '\0');
    for (const auto &label : name.split('.')) {
        if (label.isEmpty() || label.size() > 63)
            return {};
        bytes.append(char(label.size()));
        bytes.append(label);
    }
    bytes.append('\0');
    append16(bytes, type);
    append16(bytes, 1);
    return bytes;
}
Answer parse(const QByteArray &bytes, const QByteArray &question)
{
    const auto invalid = [] { return Answer{{}, 0, QStringLiteral("DoH 响应报文无效")}; };
    if (bytes.size() < 12 || bytes.size() > 65536 || question.size() < 17 ||
        u16(bytes, 0) != u16(question, 0) || u16(bytes, 4) != 1)
        return invalid();
    const auto flags = u16(bytes, 2);
    const auto rcode = flags & 15;
    if (!(flags & 0x8000) || (flags & 0x7800) || (flags & 0x0200))
        return invalid();
    if (rcode != 0 && rcode != 3)
        return {{}, 0, QStringLiteral("DoH 服务返回 DNS 错误 %1").arg(rcode)};
    qsizetype cursor = 12, expectedCursor = 12;
    QByteArray name, expected;
    if (!readName(bytes, cursor, name) || !readName(question, expectedCursor, expected) ||
        name != expected || cursor + 4 > bytes.size() || expectedCursor + 4 > question.size() ||
        bytes.mid(cursor, 4) != question.mid(expectedCursor, 4))
        return invalid();
    const auto type = u16(bytes, cursor);
    cursor += 4;
    struct Record
    {
        QByteArray owner, alias;
        QHostAddress address;
        quint32 ttl;
        quint16 priority = 0;
        QByteArray config = {};
    };
    QList<Record> records;
    const int answerCount = u16(bytes, 6);
    const int recordCount = answerCount + u16(bytes, 8) + u16(bytes, 10);
    for (int i = 0; i < recordCount; ++i) {
        QByteArray owner;
        if (!readName(bytes, cursor, owner) || cursor + 10 > bytes.size())
            return invalid();
        const auto recordType = u16(bytes, cursor);
        const auto recordClass = u16(bytes, cursor + 2);
        const auto ttl = u32(bytes, cursor + 4);
        const auto size = u16(bytes, cursor + 8);
        cursor += 10;
        const auto end = cursor + size;
        if (end > bytes.size())
            return invalid();
        if (i < answerCount && recordClass == 1) {
            Record record{owner, {}, {}, ttl};
            if (recordType == 5) {
                auto aliasCursor = cursor;
                if (!readName(bytes, aliasCursor, record.alias) || aliasCursor != end)
                    return invalid();
            } else if (recordType == type) {
                if (type == 1 && size == 4)
                    record.address = QHostAddress(u32(bytes, cursor));
                else if (type == 28 && size == 16)
                    record.address =
                        QHostAddress(reinterpret_cast<const quint8 *>(bytes.constData() + cursor));
                else if (type == Https) {
                    if (!readService(bytes, cursor, end, owner, record.priority, record.config))
                        return invalid();
                } else
                    return invalid();
            }
            if (!record.alias.isEmpty() || !record.address.isNull() || !record.config.isEmpty())
                records.append(record);
        }
        cursor = end;
    }
    if (cursor != bytes.size())
        return invalid();
    if (rcode == 3)
        return {{}, 15, {}};
    QSet<QByteArray> owners{name};
    quint32 ttl = 3600;
    // Iterate a bounded graph so an out-of-order answer cannot hide a CNAME.
    for (qsizetype step = 0; step < records.size(); ++step) {
        bool added = false;
        for (const auto &record : records) {
            if (!owners.contains(record.owner) || record.alias.isEmpty())
                continue;
            ttl = std::min(ttl, record.ttl);
            if (!owners.contains(record.alias)) {
                owners.insert(record.alias);
                added = true;
            }
        }
        if (!added)
            break;
    }
    Answer result;
    quint16 preferred = 65535;
    for (const auto &record : records) {
        if (owners.contains(record.owner) && !record.config.isEmpty() &&
            (result.echConfig.isEmpty() || record.priority < preferred)) {
            preferred = record.priority;
            result.echConfig = record.config;
            ttl = std::min(ttl, record.ttl);
        }
        if (owners.contains(record.owner) && !record.address.isNull()) {
            if (!result.addresses.contains(record.address))
                result.addresses.append(record.address);
            ttl = std::min(ttl, record.ttl);
        }
    }
    result.ttlSeconds = result.addresses.isEmpty() && result.echConfig.isEmpty() ? 15 : ttl;
    return result;
}
} // namespace EchoMusic::DohProtocol
