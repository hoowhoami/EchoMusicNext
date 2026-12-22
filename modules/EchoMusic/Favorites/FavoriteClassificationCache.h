#pragma once
#include <QJsonObject>
#include <QList>

namespace EchoMusic::FavoriteClassificationCache
{
// Scope 0 contains only public song features. Positive scopes are account IDs.
// All operations run on the classification worker, never on the GUI thread.
struct Entry
{
    QString key;
    qint64 expires;
    QJsonObject data;
};
QList<Entry> read(const QString &path, quint64 account, const QList<qint64> &missing);
void write(const QString &path, quint64 scope, const QList<Entry> &entries);
} // namespace EchoMusic::FavoriteClassificationCache
