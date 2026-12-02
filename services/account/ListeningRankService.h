#pragma once
#include "SnapshotRefresh.h"
#include "ApiClient.h"
#include "ListeningRankModel.h"
#include <QJsonObject>
#include <QElapsedTimer>
#include <array>
#include <memory>
namespace EchoMusic
{
class AccountService;
/// Account-scoped rank snapshots; three bounded server pages, no presentation objects.
class ListeningRankService final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(EchoMusic::ListeningRankModel *entries READ entries NOTIFY changed)
    Q_PROPERTY(int category READ category NOTIFY changed)
    Q_PROPERTY(QStringList labels READ labels NOTIFY changed)
    Q_PROPERTY(QVariantMap growth READ growth NOTIFY changed)
    Q_PROPERTY(bool loaded READ loaded NOTIFY changed)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(int page READ page NOTIFY changed)
    Q_PROPERTY(bool hasNext READ hasNext NOTIFY changed)
    Q_PROPERTY(QString ownRank READ ownRank NOTIFY changed)
    Q_PROPERTY(QString ownPoints READ ownPoints NOTIFY changed)
public:
    ListeningRankService(ApiClient &, AccountService &, QObject *parent = nullptr);
    ~ListeningRankService() override;
    ListeningRankModel *entries()
    {
        return m_buckets[m_category].model.get();
    }
    int category() const
    {
        return m_category;
    }
    QStringList labels() const;
    QVariantMap growth() const;
    bool loaded() const
    {
        return current().loaded;
    }
    bool loading() const
    {
        return current().request != 0;
    }
    QString error() const
    {
        return current().error;
    }
    int page() const
    {
        return current().page;
    }
    bool hasNext() const;
    QString ownRank() const;
    QString ownPoints() const;
    Q_INVOKABLE void activate();
    Q_INVOKABLE void deactivate();
    Q_INVOKABLE void selectCategory(int);
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void nextPage();
    Q_INVOKABLE void previousPage();
    Q_INVOKABLE void retry();
signals:
    void changed();

private:
    friend class ListeningRankTestAccess;
    struct Bucket
    {
        std::unique_ptr<ListeningRankModel> model;
        SnapshotRefresh publication;
        SnapshotRefresh::Token token = 0;
        QJsonObject summary;
        QString error;
        QElapsedTimer age;
        quint64 request = 0;
        int page = 1, requestedPage = 1, lastCount = 0;
        bool loaded = false;
    };
    const Bucket &current() const
    {
        return m_buckets[m_category];
    }
    void clear();
    void cancel(Bucket &);
    void load(int);
    bool valid() const;
    void succeeded(quint64, const QByteArray &);
    void failed(quint64, const QByteArray &);
    ApiClient &m_api;
    AccountService &m_account;
    quint64 m_revision = 0;
    int m_category = 0;
    bool m_active = false;
    QJsonObject m_growth;
    std::array<Bucket, 3> m_buckets;
};
} // namespace EchoMusic
