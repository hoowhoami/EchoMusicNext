#pragma once
#include "DspProviderRegistry.h"
#include <QSqlDatabase>

namespace EchoMusic
{
/// All file/SQL work belongs to this thread. Libraries use immutable SHA256
/// paths: updating a provider never overwrites a file mapped by a live graph.
class DspProviderStore final : public QObject
{
    Q_OBJECT
public:
    explicit DspProviderStore(QString directory);
    ~DspProviderStore() override;
    void open();
    void prepare(const QString &path, const QString &expectedDigest);
    void commit(QVariantMap record, const QString &installation);
    void releaseInstallation(const QString &installation, bool remove);
    void remove(const QString &id);
    void discard(const QString &path);
    void close();
signals:
    void loaded(const QVariantList &records);
    void prepared(const QVariantMap &record);
    void failed(const QString &message);

private:
    bool retire(const QString &id);
    void publish();
    void collect();
    QString m_directory;
    QSqlDatabase m_database;
};
} // namespace EchoMusic
