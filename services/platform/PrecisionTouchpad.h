#pragma once
#include <QList>
#include <QMetaType>
#include <QObject>
#include <QString>
#include <memory>
namespace EchoMusic
{
struct TouchpadContact
{
    int id = 0;
    double x = 0.0;
    double y = 0.0;
    bool tip = false;
    bool confident = false;
};
struct TouchpadFrame
{
    QList<TouchpadContact> contacts;
    double widthMm = -1.0;
    double heightMm = -1.0;
};
struct TouchpadStatus
{
    bool supported = false;
    bool devicePresent = false;
    bool reading = false;
    QString reason;
};
// GUI-thread service shared by the active wall and plugin leases.
class PrecisionTouchpad : public QObject
{
    Q_OBJECT
public:
    explicit PrecisionTouchpad(QObject *parent = nullptr);
    ~PrecisionTouchpad() override;
    virtual TouchpadStatus status() const;
    virtual bool start(QString *reason = nullptr);
    virtual void stop();
    int subscriptions() const;
signals:
    void inputError(const QString &reason);
    void interrupted();
    void frame(const EchoMusic::TouchpadFrame &frame);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};
} // namespace EchoMusic
Q_DECLARE_METATYPE(EchoMusic::TouchpadFrame)
