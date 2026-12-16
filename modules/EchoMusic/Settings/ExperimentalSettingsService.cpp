#include "SettingsKeys.h"
#include "ExperimentalSettingsService.h"
#include <QClipboard>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <utility>

namespace EchoMusic
{
ExperimentalSettingsService::ExperimentalSettingsService(ApiClient &api, AccountService &account,
                                                         SavedAccountModel &saved,
                                                         EchoMusic::SettingsStore &settings,
                                                         RelaunchService &relaunch, QObject *parent)
    : QObject(parent), m_api(api), m_account(account), m_saved(saved), m_settings(settings),
      m_relaunch(relaunch)
{
    connect(&saved, &SavedAccountModel::changed, this, &ExperimentalSettingsService::finishLogout);
    connect(&saved, &SavedAccountModel::importFinished, this,
            &ExperimentalSettingsService::finishImport);
    connect(&api, &ApiClient::sessionChanged, this, &ExperimentalSettingsService::identityChanged);
}
QVariantList ExperimentalSettingsService::userInfo() const
{
    if (m_busy || resetPending())
        return {};
    QVariantList result;
    if (m_account.userId()) {
        result.append(
            QVariantMap{{"label", tr("用户 ID")}, {"value", QString::number(m_account.userId())}});
        if (!m_account.nickname().isEmpty())
            result.append(QVariantMap{{"label", tr("昵称")}, {"value", m_account.nickname()}});
    }
    result.append(m_api.diagnosticIdentityEntries());
    return result;
}
void ExperimentalSettingsService::copyAuthorization()
{
    if (m_busy || resetPending())
        return;
    const auto header = m_api.diagnosticAuthorization();
    auto *clipboard = QGuiApplication::clipboard();
    if (header.isEmpty() || !clipboard) {
        emit notice(tr("当前没有可用的鉴权头，请先登录"), true);
        return;
    }
    clipboard->setText(header);
    emit notice(tr("鉴权头已复制"), false);
}
void ExperimentalSettingsService::copyUserInfo()
{
    if (m_busy || resetPending())
        return;
    if (!m_account.userId()) {
        emit notice(tr("当前没有可用的用户信息，请先登录"), true);
        return;
    }
    auto *clipboard = QGuiApplication::clipboard();
    if (!clipboard) {
        emit notice(tr("复制失败，请重试"), true);
        return;
    }
    QJsonObject payload{{"userid", qint64(m_account.userId())}};
    if (!m_account.nickname().isEmpty())
        payload["nickname"] = m_account.nickname();
    if (!m_account.avatarUrl().isEmpty())
        payload["pic"] = m_account.avatarUrl();
    if (m_account.expiresAtSeconds())
        payload["expires"] = qint64(m_account.expiresAtSeconds());
    const auto credentials = m_api.diagnosticIdentityEntries();
    for (const auto &value : credentials) {
        const auto entry = value.toMap();
        const auto label = entry.value("label").toString();
        const auto text = entry.value("value").toString();
        if (label == QStringLiteral("token") && !text.isEmpty())
            payload["token"] = text;
        else if (label == QStringLiteral("t1") && !text.isEmpty())
            payload["t1"] = text;
    }
    clipboard->setText(QString::fromUtf8(QJsonDocument(payload).toJson(QJsonDocument::Indented)));
    emit notice(tr("用户信息已复制"), false);
}
QString ExperimentalSettingsService::importSuccessMessage(bool loggedIn, bool existed) const
{
    if (!loggedIn)
        return tr("已恢复登录");
    return existed ? tr("账号信息已覆盖") : tr("账号已添加到账号列表");
}
void ExperimentalSettingsService::failImport(const QString &message)
{
    m_waitingForImport = false;
    m_busy = false;
    m_pendingImport.reset();
    m_importSuccessMessage.clear();
    emit changed();
    emit notice(message, true);
}
void ExperimentalSettingsService::importUserInfo(const QString &text)
{
    if (m_busy || resetPending() || m_relaunch.busy()) {
        emit notice(tr("当前有任务正在处理，请稍后重试"), true);
        return;
    }
    m_pendingImport.reset();
    AccountImport parsed;
    QString error;
    if (!parseAccountImport(text, parsed, &error)) {
        emit notice(error, true);
        return;
    }
    m_pendingImport = parsed;
    applyImport(false);
}
void ExperimentalSettingsService::confirmImportUserInfo()
{
    if (!m_pendingImport)
        return;
    applyImport(true);
}
void ExperimentalSettingsService::cancelImportUserInfo()
{
    m_pendingImport.reset();
}
void ExperimentalSettingsService::applyImport(bool overwrite)
{
    if (!m_pendingImport)
        return;
    if (m_busy || resetPending() || m_relaunch.busy()) {
        emit notice(tr("当前有任务正在处理，请稍后重试"), true);
        return;
    }
    if (!m_saved.ready() || m_saved.busy() || (m_guard && !m_guard())) {
        failImport(tr("当前有任务正在处理，请稍后重试"));
        return;
    }
    const auto imported = *m_pendingImport;
    StoredAccount existing;
    const bool existed = m_saved.findAccount(imported.userId, existing);
    if (existed && !overwrite) {
        emit importOverwriteRequested(
            imported.nickname.isEmpty()
                ? tr("账号 %1").arg(imported.userId)
                : tr("账号 %1（%2）").arg(imported.userId).arg(imported.nickname));
        return;
    }
    StoredAccount record;
    record.userId = imported.userId;
    record.token = imported.token;
    const bool overwritesCurrent = m_account.userId() == imported.userId;
    if (existed) {
        // Display fields survive a partial overwrite. Only the active account
        // keeps omitted credentials, matching the upstream merge of its live
        // session; a non-current catalog entry is replaced by imported state.
        record.nickname = imported.hasNickname ? imported.nickname : existing.nickname;
        record.avatarUrl = imported.hasAvatarUrl ? imported.avatarUrl : existing.avatarUrl;
        record.refreshCredential =
            imported.hasRefreshCredential || !overwritesCurrent
                ? imported.refreshCredential
                : existing.refreshCredential;
        record.expiresAtSeconds =
            imported.hasExpiresAtSeconds || !overwritesCurrent
                ? imported.expiresAtSeconds
                : existing.expiresAtSeconds;
        record.lastUsedAt = existing.lastUsedAt;
        record.avatarIdentityKind = existing.avatarIdentityKind;
    } else {
        record.nickname = imported.nickname;
        record.avatarUrl = imported.avatarUrl;
        record.refreshCredential = imported.refreshCredential;
        record.expiresAtSeconds = imported.expiresAtSeconds;
    }
    const bool loggedIn = m_account.userId() != 0;
    m_busy = true;
    m_waitingForImport = true;
    m_importSuccessMessage = importSuccessMessage(loggedIn, existed);
    emit changed();
    if (loggedIn && m_account.userId() != record.userId) {
        // Keep the active session untouched; only append or replace the saved
        // catalog entry in SQLite and wait for its commit.
        if (!m_saved.importAccount(record, overwrite))
            failImport(tr("当前有任务正在处理，请稍后重试"));
        return;
    }
    const QJsonObject payload{{"user_id", qint64(record.userId)},
                              {"token", record.token},
                              {"refresh_credential", record.refreshCredential},
                              {"expires_at_seconds", record.expiresAtSeconds},
                              {"nickname", record.nickname},
                              {"avatar_url", record.avatarUrl}};
    if (!m_saved.adoptImportedSession(QJsonDocument(payload).toJson(QJsonDocument::Compact)))
        failImport(EchoMusic::accountImportIncompleteError());
}
void ExperimentalSettingsService::finishImport(bool success)
{
    if (!m_waitingForImport)
        return;
    m_waitingForImport = false;
    m_busy = false;
    const auto message = std::exchange(m_importSuccessMessage, QString());
    m_pendingImport.reset();
    emit changed();
    if (!success) {
        emit notice(tr("无法保存或读取本地账号，请重试"), true);
        return;
    }
    emit notice(message, false);
    emit importCompleted();
}
void ExperimentalSettingsService::resetDeviceIdentity()
{
    if (m_busy || resetPending() || m_relaunch.busy())
        return;
    if (!m_saved.ready() || m_saved.busy() || (m_guard && !m_guard())) {
        emit notice(tr("当前有任务正在处理，请稍后重试"), true);
        return;
    }
    m_busy = true;
    emit changed();
    emit identityChanged();
    // logout() invalidates in-flight requests immediately; its queued SQLite
    // removal must succeed before a packaged application can relaunch.
    m_saved.logout();
    m_waitingForLogout = true;
    finishLogout();
}
void ExperimentalSettingsService::finishLogout()
{
    if (!m_waitingForLogout || m_saved.busy())
        return;
    m_waitingForLogout = false;
    m_busy = false;
    emit changed();
    if (!m_saved.errorMessage().isEmpty()) {
        emit notice(tr("账号退出未能保存，设备身份尚未重置，请重试"), true);
        return;
    }
    if (!DeviceIdentity::resetOnRestart(m_settings)) {
        emit notice(tr("设备身份清除失败，请检查本地存储后重试"), true);
        return;
    }
    emit changed();
    if (m_relaunch.automaticRestart())
        m_relaunch.restart();
    else
        emit notice(tr("设备身份已清除，请手动重启应用后再登录"), false);
}
} // namespace EchoMusic

namespace EchoMusic
{
bool ExperimentalSettingsService::resetPending() const
{
    return m_settings.value(SettingsKeys::Network::ResetDeviceIdentity).toBool();
}
} // namespace EchoMusic
