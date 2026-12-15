#pragma once

#include <QImage>
#include <QVector2D>
#include <QQuickItem>
#include <QtQml/qqmlregistration.h>

namespace EchoMusic
{
class CoverTrim : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    Q_INVOKABLE QVector2D inset(QQuickItem *cover) const;
    static QPoint margins(const QImage &image);
};
} // namespace EchoMusic
