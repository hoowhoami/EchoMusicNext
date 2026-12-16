#pragma once
#include <QObject>
#include <QtQml/qqmlregistration.h>

namespace EchoMusic
{
/// Copies only the supplied diagnostic text and the current runtime environment.
/// No clipboard reads, log collection or retained report state.
class EchoErrorReport : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
public:
    static constexpr auto mimeType = "application/x-echomusicnext-error-report";
    Q_INVOKABLE void copy(const QString &details);
signals:
    void copied();
};
} // namespace EchoMusic
