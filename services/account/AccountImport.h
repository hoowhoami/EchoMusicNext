#pragma once

#include <QString>
#include <QtGlobal>

namespace EchoMusic
{
/// Parsed credentials from an explicit experimental import (auth header or JSON).
/// Device fields are intentionally ignored; only account state is imported.
struct AccountImport
{
    quint64 userId = 0;
    QString token;
    QString refreshCredential;
    QString nickname;
    QString avatarUrl;
    qint64 expiresAtSeconds = 0;
    bool hasRefreshCredential = false;
    bool hasNickname = false;
    bool hasAvatarUrl = false;
    bool hasExpiresAtSeconds = false;
};

/// User-facing explanation shared by parsing and the failed adoption fallback.
QString accountImportIncompleteError();

/// Accepts `key=value;...` auth headers (optionally prefixed with
/// Authorization:/Cookie:) and JSON objects. Returns false with a
/// user-facing error when no positive userid + token can be extracted.
bool parseAccountImport(const QString &text, AccountImport &result, QString *error = nullptr);
} // namespace EchoMusic
