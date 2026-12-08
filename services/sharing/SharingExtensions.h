#pragma once
#include "ShareTarget.h"
#include <QObject>
#include <QPointer>
#include <QVariantMap>
#include <functional>
#include <memory>

namespace EchoMusic
{
/// Application-owned asynchronous extension chain. Deleting the caller lifetime
/// cancels the current attempt, including the provider's linked work.
class SharingExtensions final : public QObject
{
    Q_OBJECT
public:
    struct Result
    {
        QVariant value;
        QString errorCode;
    };
    using Reply = std::function<void(Result)>;
    struct Provider
    {
        QString key, revision;
        int priority = 0;
        bool resolver = false;
        QStringList types;
        std::function<bool()> valid;
        std::function<void(const QVariantMap &, QObject *, Reply)> invoke;
    };
    explicit SharingExtensions(QObject *parent);
    ~SharingExtensions() override;
    bool add(Provider);
    void remove(const QString &key, const QString &revision);
    bool hasHandlers() const;
    bool invoking(const QString &keyPrefix) const;
    QObject *resolve(const QString &text, const QString &source, QObject *lifetime, Reply);
    QObject *handle(const QVariantMap &payload, QObject *lifetime, Reply);
    void reset();
signals:
    void changed();

private:
    struct Run;
    QObject *start(bool resolver, const QVariantMap &, QObject *, Reply);
    void next(const std::shared_ptr<Run> &);
    void finish(const std::shared_ptr<Run> &, Result);
    QList<Provider> m_providers;
    QList<QPointer<QObject>> m_jobs;
    QHash<QString, int> m_invoking;
};
/// Bounded public JSON boundary shared by the SDK and native pipeline.
QVariantMap shareTargetValue(const ShareTarget &);
std::optional<ShareTarget> shareTargetFromValue(const QVariant &);
} // namespace EchoMusic
