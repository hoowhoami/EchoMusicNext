#pragma once
#include <QColor>
#include <QFont>
#include <QObject>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

namespace EchoMusic
{
/// Native font fitting and escaped highlight spans. Holds no song/query state.
class EchoTextPresentation : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
public:
    explicit EchoTextPresentation(QObject *parent = nullptr) : QObject(parent) {}
    Q_INVOKABLE QVariantMap fitArtists(const QVariantList &artists, const QFont &font, qreal width,
                                       qreal spacing) const;
    Q_INVOKABLE QString highlighted(const QString &displayText, const QString &sourceText,
                                    const QVariantList &ranges, const QColor &color) const;
};
} // namespace EchoMusic
