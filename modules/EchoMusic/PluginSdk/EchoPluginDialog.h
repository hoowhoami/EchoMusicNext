#pragma once
#include "EchoPluginOperation.h"
#include <QPointer>
class QQmlComponent;
namespace EchoMusic
{
class EchoPluginContext;
/// Owns one on-demand main-window popup and its presentation scope.
class EchoPluginDialog final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Created by ui.showDialog")
    Q_PROPERTY(bool active READ active NOTIFY changed)
    Q_PROPERTY(bool loading READ loading WRITE setLoading NOTIFY changed)
    Q_PROPERTY(QString loadingText READ loadingText WRITE setLoadingText NOTIFY changed)
    Q_PROPERTY(QString errorMessage READ errorMessage WRITE setErrorMessage NOTIFY changed)
    Q_PROPERTY(bool contentReady READ contentReady NOTIFY changed)
public:
    explicit EchoPluginDialog(EchoPluginContext &, EchoPluginOperation *);
    ~EchoPluginDialog() override;
    bool active() const
    {
        return !m_finished && (m_owner != nullptr || (m_opening && !m_opening->finished()));
    }
    bool loading() const
    {
        return active() && m_errorMessage.isEmpty() && (!m_bodyReady || m_loading);
    }
    bool contentReady() const
    {
        return active() && m_bodyReady && !m_loading && m_errorMessage.isEmpty();
    }
    QString loadingText() const
    {
        return m_loadingText;
    }
    QString errorMessage() const
    {
        return m_errorMessage;
    }
    void setLoading(bool);
    void setLoadingText(const QString &);
    void setErrorMessage(const QString &);
    void open(const QVariantMap &, EchoPluginOperation *);
    Q_INVOKABLE void close();
signals:
    void changed();
    void closed();
private slots:
    void ready();
    void bodyLoaded();
    void finished();
    void retirePresentation();
    void failed();

private:
    EchoPluginContext &m_scope;
    QPointer<QObject> m_owner;
    QPointer<QQmlComponent> m_component;
    QPointer<EchoPluginOperation> m_opening;
    QString m_loadingText, m_errorMessage;
    bool m_loading = false, m_bodyReady = false, m_finished = false, m_closing = false;
    bool m_componentError = false;
};
} // namespace EchoMusic
