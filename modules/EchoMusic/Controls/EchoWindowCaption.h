#pragma once
#include "WindowCaption.h"
#include <QQuickItem>
#include <QGuiApplication>
#include <QOperatingSystemVersion>
#include <QtQml/qqmlregistration.h>

namespace EchoMusic
{
class EchoWindowCaption : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(bool menuOnPress READ menuOnPress CONSTANT FINAL)
    Q_PROPERTY(bool snapLayouts READ snapLayouts CONSTANT FINAL)
public:
    bool snapLayouts() const
    {
#ifdef Q_OS_WIN
        return QOperatingSystemVersion::current().microVersion() >= 22000;
#else
        return false;
#endif
    }
    bool menuOnPress() const
    {
        return QGuiApplication::platformName().startsWith(QStringLiteral("wayland"));
    }
    Q_INVOKABLE void showMenu(QQuickItem *area, QPointF position) const
    {
        WindowCaption::showMenu(area, position);
    }
    Q_INVOKABLE void registerMaximize(QQuickItem *button) const
    {
        WindowCaption::registerMaximize(button);
    }
};
} // namespace EchoMusic
