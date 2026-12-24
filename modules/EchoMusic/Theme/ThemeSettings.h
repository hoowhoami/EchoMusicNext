#pragma once
#include <QVariantMap>
#include <QVariantList>

namespace EchoMusic::ThemeSettings
{
struct Builtin
{
    QString key, title, description;
    QStringList sections;
};
const QList<Builtin> &builtins();
const Builtin *builtin(const QString &key);
bool validMode(const QVariant &value);
bool validColor(const QVariant &value);
bool validNumber(const QVariant &value, double low, double high);

/// One schema supplies the host profiles and the managed subset of each plugin's private settings.
/// Presets supply optional sections. All theme plugins also get a background shade control.
struct Schema
{
    QString base;
    QVariantList sections;
    QVariantMap defaults;
    QString expand(const QString &preset, const QVariant &requested = {},
                   const QString &defaultMode = {}, const QString &themeType = {});
    QString validate(const QVariantMap &values) const;
    QVariantMap recipe(const QVariantMap &values) const;
};
void merge(QVariantMap &recipe, const QVariantMap &patch);
} // namespace EchoMusic::ThemeSettings
