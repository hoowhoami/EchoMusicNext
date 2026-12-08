#pragma once
#include "ShareTarget.h"
#include "SharingExtensions.h"
#include <QObject>
#include <QVariantMap>

namespace EchoMusic
{
class AccountService;
/// Application-owned publisher. Metadata is read from accepted native domain
/// projections; it owns neither a playback queue nor another account snapshot.
class SharingCommands final : public QObject
{
    Q_OBJECT
public:
    explicit SharingCommands(AccountService &, QObject *parent = nullptr);
    bool shareSong(const QString &hash, const QString &title, quint64 albumId, quint64 songId,
                   const QVariantMap &metadata = {});
    Q_INVOKABLE bool sharePlaylist(const QVariantMap &detail, const QString &fallbackId = {});
    Q_INVOKABLE bool shareArtist(const QString &id, const QString &title);
    Q_INVOKABLE bool shareAlbum(const QString &id, const QString &title);
    Q_INVOKABLE bool shareRoom(const QString &id, const QString &title);
    bool copyTarget(const ShareTarget &, const QString &title = {});
    bool shareTarget(const ShareTarget &, const QString &title = {},
                     const QVariantMap &metadata = {});
    /// SDK calls use their operation as lifetime; native entry points use this
    /// owner. Explicit copyTarget bypasses handlers, preventing share recursion.
    QObject *requestShare(const ShareTarget &, const QString &, const QVariantMap &, QObject *,
                          SharingExtensions::Reply);
    QVariantMap payload(const ShareTarget &, const QString &, const QVariantMap & = {}) const;
    SharingExtensions *extensions() const
    {
        return m_extensions;
    }
    void invalidateSession();
    void setOpener(std::function<bool(const ShareTarget &)> opener);
    bool openTarget(const ShareTarget &);
    QString sharerName() const;
signals:
    /// Sent before touching the clipboard, so our own copy never offers itself
    /// back to the user as a newly received invitation.
    void copied(const QString &text);
    void notice(const QString &message, bool warning);

private:
    AccountService &m_account;
    SharingExtensions *m_extensions;
    QPointer<QObject> m_pendingShare;
    std::function<bool(const ShareTarget &)> m_opener;
};
QString playlistShareId(const QVariantMap &detail, const QString &fallbackId = {});
} // namespace EchoMusic
