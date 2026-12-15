#pragma once

#include <QImage>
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
    Q_INVOKABLE qreal inset(QQuickItem *cover) const;
    static int margin(const QImage &image);
};
} // namespace EchoMusic
