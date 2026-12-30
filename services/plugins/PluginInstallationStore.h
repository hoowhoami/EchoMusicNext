#pragma once
#include "PluginPaths.h"
#include <QVariantList>
#include <optional>

namespace EchoMusic
{
/// One atomic catalog, including retained-data provenance. No EchoMusic::SettingsStore mirror.
class PluginInstallationStore
{
public:
    explicit PluginInstallationStore(QString root) : m_paths(std::move(root)) {}
    QVariantList records(QString *error = nullptr, QVariantMap *dspReleases = nullptr) const;
    QString save(const QVariantList &records) const;
    QVariantList retained(QString *error = nullptr) const;
    QString retain(const QVariantMap &record, bool keep) const;
    QString prepareData(const QString &id, const QVariantMap &origin) const;
    QString removeRetained(const QString &key) const;
    QString detach(const QVariantMap &record, bool keepData,
                   std::optional<bool> removeEngines = {}) const;
    QString finishDspRelease(const QString &installation) const;
    QString recoverDataMove() const;
    static bool validToken(const QString &token);
    static bool validRetainedPath(const QString &id, const QString &relative);

private:
    QVariantMap read(QString *error) const;
    QString write(const QVariantMap &catalog) const;
    PluginPaths m_paths;
};
} // namespace EchoMusic
