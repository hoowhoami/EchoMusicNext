#include "SharingCommands.h"
#include "AccountService.h"
#include <QClipboard>
#include <QGuiApplication>

namespace EchoMusic
{
QString playlistShareId(const QVariantMap &detail, const QString &fallback)
{
    const auto global = detail.value("global_id").toString().trimmed();
    const auto creatorGlobal = detail.value("creator_global_id").toString().trimmed();
    if (global.startsWith("collection_"))
        return global;
    if (creatorGlobal.startsWith("collection_"))
        return creatorGlobal;
    const auto user = detail.value("creator_id").toULongLong();
    const auto list = detail.value("creator_list_id").toULongLong();
    if (user && list)
        return QStringLiteral("collection_3_%1_%2_0").arg(user).arg(list);
    if (!global.isEmpty())
        return global;
    if (!creatorGlobal.isEmpty())
        return creatorGlobal;
    const auto id = detail.value("public_id").toULongLong();
    return id ? QString::number(id) : fallback.trimmed();
}
SharingCommands::SharingCommands(AccountService &account, QObject *parent)
    : QObject(parent), m_account(account), m_extensions(new SharingExtensions(this))
{
    connect(&account, &AccountService::sessionAdopted, this, &SharingCommands::invalidateSession);
}
void SharingCommands::invalidateSession()
{
    m_pendingShare.clear();
    m_extensions->reset();
}
void SharingCommands::setOpener(std::function<bool(const ShareTarget &)> opener)
{
    m_opener = std::move(opener);
}
bool SharingCommands::openTarget(const ShareTarget &target)
{
    return validShareTarget(target) && m_opener && m_opener(target);
}
QVariantMap SharingCommands::payload(const ShareTarget &target, const QString &title,
                                     const QVariantMap &metadata) const
{
    return {{"target", shareTargetValue(target)},
            {"title", title},
            {"metadata", metadata},
            {"text", shareText(target, title, sharerName())},
            {"url", shareWebUrl(target).toString(QUrl::FullyEncoded)},
            {"appUrl", shareAppUrl(target).toString(QUrl::FullyEncoded)}};
}
QObject *SharingCommands::requestShare(const ShareTarget &target, const QString &title,
                                       const QVariantMap &metadata, QObject *lifetime,
                                       SharingExtensions::Reply reply)
{
    if (m_pendingShare || !validShareTarget(target) || shareAppUrl(target).isEmpty())
        return nullptr;
    const QPointer<SharingCommands> self(this);
    auto *job = m_extensions->handle(
        payload(target, title, metadata), lifetime,
        [self, target, title, reply = std::move(reply)](SharingExtensions::Result result) {
            if (!self)
                return;
            self->m_pendingShare.clear();
            if (result.errorCode.isEmpty() && !result.value.toBool())
                result.value = self->copyTarget(target, title);
            reply(std::move(result));
        });
    m_pendingShare = job;
    return job;
}
bool SharingCommands::shareTarget(const ShareTarget &target, const QString &title,
                                  const QVariantMap &metadata)
{
    if (m_pendingShare)
        return false;
    if (!m_extensions->hasHandlers())
        return copyTarget(target, title);
    return requestShare(target, title, metadata, this, [](auto) {}) != nullptr;
}
QString SharingCommands::sharerName() const
{
    const auto name = m_account.nickname().trimmed();
    return name.isEmpty() ? QStringLiteral("EchoMusic") : name;
}
bool SharingCommands::copyTarget(const ShareTarget &target, const QString &title)
{
    const auto text = shareText(target, title, sharerName());
    if (text.isEmpty() || !qGuiApp)
        return false;
    emit copied(text);
    QGuiApplication::clipboard()->setText(text);
    emit notice(tr("分享链接已复制"), false);
    return true;
}
bool SharingCommands::shareSong(const QString &hash, const QString &title, quint64 albumId,
                                quint64 songId, const QVariantMap &metadata)
{
    ShareTarget target{ShareResource::Song, hash.trimmed().toLower(), {}};
    if (albumId)
        target.query.insert("albumId", QString::number(albumId));
    if (songId)
        target.query.insert("albumAudioId", QString::number(songId));
    return shareTarget(target, title, metadata);
}
bool SharingCommands::sharePlaylist(const QVariantMap &detail, const QString &fallback)
{
    return shareTarget({ShareResource::Playlist, playlistShareId(detail, fallback), {}},
                       detail.value("title").toString(), detail);
}
bool SharingCommands::shareArtist(const QString &id, const QString &title)
{
    return shareTarget({ShareResource::Artist, id.trimmed(), {}}, title);
}
bool SharingCommands::shareAlbum(const QString &id, const QString &title)
{
    return shareTarget({ShareResource::Album, id.trimmed(), {}}, title);
}
bool SharingCommands::shareRoom(const QString &id, const QString &title)
{
    return shareTarget({ShareResource::ListenTogether,
                        id.trimmed(),
                        {{"roomType", "0"}, {"roomName", title.trimmed()}}},
                       title);
}
} // namespace EchoMusic
