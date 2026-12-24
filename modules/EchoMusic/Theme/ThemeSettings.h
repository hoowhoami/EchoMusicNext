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
/// An omitted list inherits the preset. An explicit empty list keeps only its base appearance.
struct Schema
{
    QString base;
    QVariantList sections;
    QVariantMap defaults;
    QString expand(const QString &preset, const QVariant &requested = {},
                   const QString &defaultMode = {});
    QString validate(const QVariantMap &values) const;
    QVariantMap recipe(const QVariantMap &values) const;
};
void merge(QVariantMap &recipe, const QVariantMap &patch);
} // namespace EchoMusic::ThemeSettings
