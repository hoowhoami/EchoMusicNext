#include "AccountImport.h"
#include <QCoreApplication>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QRegularExpression>
#include <cmath>

namespace
{
void setError(QString *error, const QString &message)
{
    if (error)
        *error = message;
}

/// JSON numbers are accepted only when they round-trip as safe integers.
constexpr double maxSafeInteger = 9007199254740991.0;

QString stringValue(const QJsonValue &value)
{
    if (value.isString())
        return value.toString().trimmed();
    if (value.isDouble()) {
        const double number = value.toDouble();
        if (std::isfinite(number) && number >= 0 && number <= maxSafeInteger &&
            number == double(qint64(number)))
            return QString::number(qint64(number));
    }
    return {};
}

bool isPresent(const QJsonValue &value)
{
    return !value.isUndefined() && !value.isNull() &&
           !(value.isString() && value.toString().isEmpty());
}

template <typename... Values>
QJsonValue pickValue(const Values &...values)
{
    QJsonValue picked;
    const auto consider = [&](const QJsonValue &value) {
        if (!isPresent(picked) && isPresent(value))
            picked = value;
    };
    (consider(QJsonValue(values)), ...);
    return picked;
}

bool parsePositiveInt(const QString &raw, qint64 &out)
{
    // Upstream accepts the leading decimal digits of a pasted textual id and
    // ignores trailing text; keep that contract explicit for header fields.
    static const QRegularExpression leadingDigits(QStringLiteral("^\\d+"));
    const auto match = leadingDigits.match(raw.trimmed());
    if (!match.hasMatch())
        return false;
    bool ok = false;
    const auto value = match.captured().toLongLong(&ok);
    if (!ok || value <= 0 || value > qint64(maxSafeInteger))
        return false;
    out = value;
    return true;
}

bool parsePositiveInt(const QJsonValue &value, qint64 &out)
{
    if (value.isDouble()) {
        const double number = value.toDouble();
        if (!std::isfinite(number) || number <= 0 || number > maxSafeInteger ||
            number != double(qint64(number)))
            return false;
        out = qint64(number);
        return true;
    }
    if (value.isString())
        return parsePositiveInt(value.toString(), out);
    return false;
}

bool parseJsonImport(const QString &raw, EchoMusic::AccountImport &result, QString *error)
{
    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(raw.toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        setError(error,
                 QCoreApplication::translate("AccountImport", "JSON 格式不正确，请检查后重试"));
        return false;
    }
    if (!document.isObject()) {
        setError(error, QCoreApplication::translate("AccountImport", "导入内容需为 JSON 对象"));
        return false;
    }
    const auto record = document.object();
    const auto objectAt = [](const QJsonObject &object, const QString &key) {
        const auto value = object.value(key);
        return value.isObject() ? value.toObject() : QJsonObject{};
    };
    const auto nonEmpty = [](const QJsonObject &object) { return !object.isEmpty(); };
    const auto userInfo = nonEmpty(objectAt(record, QStringLiteral("userinfo")))
                              ? objectAt(record, QStringLiteral("userinfo"))
                              : objectAt(record, QStringLiteral("user_info"));
    const auto profile = objectAt(record, QStringLiteral("profile"));
    const auto data = objectAt(record, QStringLiteral("data"));
    const auto info = objectAt(record, QStringLiteral("info"));
    const auto primary = nonEmpty(userInfo)         ? userInfo
                         : nonEmpty(profile)        ? profile
                         : nonEmpty(info)           ? info
                         : nonEmpty(data)           ? data
                                                    : record;
    const auto account = objectAt(record, QStringLiteral("account"));
    const auto firstObject = [&](const QString &key) {
        const auto fromRecord = objectAt(record, key);
        if (nonEmpty(fromRecord))
            return fromRecord;
        const auto fromPrimary = objectAt(primary, key);
        if (nonEmpty(fromPrimary))
            return fromPrimary;
        return QJsonObject{};
    };
    auto extendsInfo = firstObject(QStringLiteral("extends"));
    if (extendsInfo.isEmpty())
        extendsInfo = firstObject(QStringLiteral("extendsInfo"));
    auto detail = objectAt(record, QStringLiteral("detail"));
    if (detail.isEmpty())
        detail = objectAt(primary, QStringLiteral("detail"));
    if (detail.isEmpty() && !extendsInfo.isEmpty())
        detail = objectAt(extendsInfo, QStringLiteral("detail"));

    const auto idValue = pickValue(
        record.value("userid"), record.value("userId"), record.value("user_id"),
        record.value("uid"), record.value("id"), primary.value("userid"),
        primary.value("userId"), primary.value("user_id"), primary.value("uid"),
        primary.value("id"), account.value("userid"), account.value("userId"),
        account.value("user_id"), account.value("uid"), account.value("id"),
        detail.value("userid"), detail.value("userId"), detail.value("user_id"),
        detail.value("uid"), detail.value("id"));
    qint64 userId = 0;
    const bool hasValidId = !idValue.isUndefined() && parsePositiveInt(idValue, userId);

    const auto token = stringValue(pickValue(record.value("token"), primary.value("token"),
                                             account.value("token")));
    if (!hasValidId || token.isEmpty()) {
        setError(error, EchoMusic::accountImportIncompleteError());
        return false;
    }

    const auto username = stringValue(pickValue(primary.value("username"),
                                                primary.value("userName"),
                                                record.value("username"),
                                                record.value("userName"),
                                                account.value("username")));
    const auto nickname = stringValue(pickValue(primary.value("nickname"),
                                                primary.value("userName"),
                                                primary.value("username"),
                                                record.value("nickname"),
                                                record.value("userName"), QJsonValue(username)));
    const auto avatar = stringValue(pickValue(primary.value("pic"), primary.value("userPic"),
                                              primary.value("avatar"), profile.value("avatarUrl"),
                                              profile.value("avatar"), record.value("pic"),
                                              record.value("userPic"), record.value("avatar")));
    const auto refreshCredential = stringValue(pickValue(record.value("t1"), primary.value("t1"),
                                                         account.value("t1")));
    qint64 expires = 0;
    const auto expiresValue =
        pickValue(primary.value("expires"), record.value("expires"), account.value("expires"));
    const bool hasExpires = !expiresValue.isUndefined() && parsePositiveInt(expiresValue, expires);

    result.userId = quint64(userId);
    result.token = token;
    result.nickname = nickname;
    result.hasNickname = !nickname.isEmpty();
    result.avatarUrl = avatar;
    result.hasAvatarUrl = !avatar.isEmpty();
    result.refreshCredential = refreshCredential;
    result.hasRefreshCredential = !refreshCredential.isEmpty();
    result.expiresAtSeconds = hasExpires ? expires : 0;
    result.hasExpiresAtSeconds = hasExpires;
    return true;
}

bool parseHeaderImport(const QString &raw, EchoMusic::AccountImport &result, QString *error)
{
    static const QRegularExpression prefix(
        QStringLiteral("^\\s*(?:authorization|cookie)\\s*[:：]\\s*"),
        QRegularExpression::CaseInsensitiveOption);
    auto body = raw;
    body.remove(prefix);
    static const QRegularExpression separator(QStringLiteral("[;\\n\\r]+"));
    // Header aliases normalize to the public payload fields; later occurrences
    // win. Device fields are deliberately absent from this mapping.
    QHash<QString, QString> fields;
    for (const auto &part : body.split(separator, Qt::SkipEmptyParts)) {
        const auto equals = part.indexOf('=');
        if (equals <= 0)
            continue;
        const auto key = part.left(equals).trimmed().toLower();
        const auto value = part.mid(equals + 1).trimmed();
        if (value.isEmpty())
            continue;
        QString target;
        if (key == QStringLiteral("userid") || key == QStringLiteral("user_id") ||
            key == QStringLiteral("uid"))
            target = QStringLiteral("userid");
        else if (key == QStringLiteral("token"))
            target = QStringLiteral("token");
        else if (key == QStringLiteral("t1"))
            target = QStringLiteral("t1");
        else if (key == QStringLiteral("nickname") || key == QStringLiteral("username") ||
                 key == QStringLiteral("user_name"))
            target = QStringLiteral("nickname");
        else if (key == QStringLiteral("pic") || key == QStringLiteral("userpic") ||
                 key == QStringLiteral("avatar"))
            target = QStringLiteral("pic");
        else if (key == QStringLiteral("expires"))
            target = QStringLiteral("expires");
        if (!target.isEmpty())
            fields.insert(target, value);
    }
    qint64 userId = 0;
    if (fields.contains(QStringLiteral("userid")))
        parsePositiveInt(fields.value(QStringLiteral("userid")), userId);
    const auto token = fields.value(QStringLiteral("token"));
    if (!userId || token.isEmpty()) {
        setError(error, EchoMusic::accountImportIncompleteError());
        return false;
    }
    qint64 expires = 0;
    const bool hasExpires = fields.contains(QStringLiteral("expires")) &&
                            parsePositiveInt(fields.value(QStringLiteral("expires")), expires);
    result.userId = quint64(userId);
    result.token = token;
    result.nickname = fields.value(QStringLiteral("nickname"));
    result.hasNickname = !result.nickname.isEmpty();
    result.avatarUrl = fields.value(QStringLiteral("pic"));
    result.hasAvatarUrl = !result.avatarUrl.isEmpty();
    result.refreshCredential = fields.value(QStringLiteral("t1"));
    result.hasRefreshCredential = !result.refreshCredential.isEmpty();
    result.expiresAtSeconds = hasExpires ? expires : 0;
    result.hasExpiresAtSeconds = hasExpires;
    return true;
}
} // namespace

namespace EchoMusic
{
QString accountImportIncompleteError()
{
    return QCoreApplication::translate("AccountImport",
                                       "导入信息不完整，需包含有效的 userid 与 token");
}

bool parseAccountImport(const QString &text, AccountImport &result, QString *error)
{
    result = {};
    auto raw = text;
    if (!raw.isEmpty() && raw.front() == QChar(0xFEFF))
        raw.remove(0, 1);
    raw = raw.trimmed();
    if (raw.isEmpty()) {
        setError(error,
                 QCoreApplication::translate("AccountImport", "请先粘贴要导入的用户信息"));
        return false;
    }
    if (raw.startsWith('{'))
        return parseJsonImport(raw, result, error);
    return parseHeaderImport(raw, result, error);
}
} // namespace EchoMusic
