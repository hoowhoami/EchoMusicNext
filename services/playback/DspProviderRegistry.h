#pragma once
#include "NativeBridge.h"
#include <QAbstractListModel>
#include <QThread>
#include <QUrl>
#include <functional>

namespace EchoMusic
{
class DspProviderStore;

/// Application-owned trusted native DSP catalog; this is separate from QML/JS
/// plugins. ABI inspection happens on Rust's non-real-time actor, never the GUI.
class DspProviderRegistry final : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(QVariantList options READ options NOTIFY changed)
    Q_PROPERTY(int count READ count NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY changed)
public:
    DspProviderRegistry(NativeBridge &native, const QString &directory, QObject *parent = nullptr);
    ~DspProviderRegistry() override;
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    int count() const
    {
        return m_rows.size();
    }
    bool busy() const
    {
        return m_busy;
    }
    QString errorMessage() const
    {
        return m_error;
    }
    QVariantList options() const;
    QVariantMap record(const QString &id) const;
    Q_INVOKABLE void importFile(const QUrl &url);
    // A bundled import is verified before inspection and registered without
    // changing playback. Both callbacks run on the registry thread.
    using InstallGuard = std::function<bool(const QString &providerId)>;
    using InstallResult = std::function<void(const QVariantMap &, const QString &)>;
    bool installBundled(const QString &path, const QString &digest, const QString &installation,
                        InstallGuard permitted, InstallResult finished);
    bool hasInstallation(const QString &installation) const;
    QStringList exclusiveEngines(const QString &installation) const;
    using ReleaseResult = std::function<void(const QString &error)>;
    void releaseInstallation(const QString &installation, bool remove, ReleaseResult finished);
    void remove(const QString &id);
signals:
    void changed();
    void restored();
    void imported(const QString &id);
    void notice(const QString &message, bool success);

private:
    void prepareImport(const QString &path, const QString &digest);
    void fail(const QString &message);
    QString m_installation;
    ReleaseResult m_released;
    InstallGuard m_permitted;
    InstallResult m_finished;
    NativeBridge &m_native;
    QThread m_thread;
    DspProviderStore *m_store;
    QVariantList m_rows;
    QVariantMap m_candidate;
    QString m_error, m_importing, m_removing;
    quint64 m_probe = 0;
    bool m_busy = true, m_restored = false;
};
} // namespace EchoMusic
