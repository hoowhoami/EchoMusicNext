#pragma once
#include <QObject>
#include "EchoUiContentFactory.h"
#include "EchoPluginOperation.h"
#include <QPointer>
#include <QRectF>
#include <QTransform>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>
namespace EchoMusic
{
class EchoUiPartRegistration;
class EchoUiContentFactory;
class EchoUiPresentation;
class EchoUiPartRegistry;
class EchoPluginContext;
class EchoPluginOperation;
class EchoUiPartRef final : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Returned by ui.parts")
    Q_PROPERTY(QString parentId READ parentId NOTIFY structureChanged)
    Q_PROPERTY(QString address READ address NOTIFY structureChanged)
    Q_PROPERTY(QString scope READ scope NOTIFY structureChanged)
    Q_PROPERTY(QString resourceKey READ resourceKey NOTIFY structureChanged)
    Q_PROPERTY(bool persistent READ persistent NOTIFY structureChanged)
    Q_PROPERTY(QString layoutKind READ layoutKind NOTIFY structureChanged)
    Q_PROPERTY(QString layoutEngine READ layoutEngine NOTIFY structureChanged)
    Q_PROPERTY(QStringList insertionPositions READ insertionPositions NOTIFY structureChanged)
    Q_PROPERTY(bool automatic READ automatic NOTIFY structureChanged)
    Q_PROPERTY(QString owner READ owner CONSTANT)
    Q_PROPERTY(bool composable READ composable NOTIFY structureChanged)
    Q_PROPERTY(int contractVersion READ contractVersion CONSTANT)
    Q_PROPERTY(QString id READ id CONSTANT)
    Q_PROPERTY(QString revision READ id CONSTANT)
    Q_PROPERTY(QString role READ role CONSTANT)
    Q_PROPERTY(QString key READ key CONSTANT)
    Q_PROPERTY(QString surface READ surface NOTIFY structureChanged)
    Q_PROPERTY(QString window READ window CONSTANT)
    Q_PROPERTY(bool valid READ valid NOTIFY invalidated)
    Q_PROPERTY(bool visible READ visible NOTIFY visibleChanged)
    Q_PROPERTY(QSizeF localSize READ localSize NOTIFY localSizeChanged)
    Q_PROPERTY(QRectF geometry READ geometry NOTIFY geometryChanged)
    Q_PROPERTY(qreal scrollPosition READ scrollPosition NOTIFY scrollPositionChanged)
    Q_PROPERTY(bool scrollAtBottom READ scrollAtBottom NOTIFY scrollAtBottomChanged)
    Q_PROPERTY(QVariantMap state READ state NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap modelContext READ modelContext NOTIFY modelContextChanged)
    Q_PROPERTY(QVariantMap stateSchema READ stateSchema NOTIFY stateChanged)
    Q_PROPERTY(QVariantMap actionSchema READ actionSchema NOTIFY structureChanged)
    Q_PROPERTY(QVariantMap visuals READ visuals NOTIFY visualsChanged)
    Q_PROPERTY(QVariantMap visualSources READ visualSources NOTIFY visualsChanged)
    Q_PROPERTY(QVariantMap palette READ palette NOTIFY paletteChanged)
    Q_PROPERTY(QStringList properties READ properties NOTIFY structureChanged)
    Q_PROPERTY(QStringList actions READ actions CONSTANT)
    Q_PROPERTY(bool replaceable READ replaceable CONSTANT)
public:
    EchoUiPartRef(EchoPluginContext &, EchoUiPartRegistration &, QObject *parent = nullptr);
    ~EchoUiPartRef() override;
    QString id() const
    {
        return m_id;
    }
    QString role() const
    {
        return m_role;
    }
    QString key() const
    {
        return m_key;
    }
    QString surface() const;
    QString window() const
    {
        return m_window;
    }
    QString parentId() const;
    QString address() const;
    QString scope() const;
    QString resourceKey() const;
    bool persistent() const;
    QString layoutKind() const;
    QString layoutEngine() const;
    QStringList insertionPositions() const;
    bool automatic() const;
    QString owner() const
    {
        return m_owner;
    }
    bool composable() const;
    int contractVersion() const
    {
        return 1;
    }
    EchoUiContentFactory *hostContent() const
    {
        return m_content;
    }
    void setHostContent(EchoUiContentFactory *factory)
    {
        m_content = factory;
    }
    bool valid() const;
    bool visible() const;
    QSizeF localSize() const;
    QRectF geometry() const;
    QVariantMap visuals() const;
    QVariantMap visualSources() const;
    QVariantMap palette() const;
    qreal scrollPosition() const;
    bool scrollAtBottom() const;
    QVariantMap state() const;
    QVariantMap modelContext() const;
    QVariantMap stateSchema() const;
    QVariantMap actionSchema() const;
    Q_INVOKABLE QVariantMap mapPoint(const QVariantMap &point,
                                     const QString &space = "window") const;
    QStringList properties() const;
    QStringList actions() const
    {
        return m_actions;
    }
    bool replaceable() const
    {
        return m_replaceable;
    }
    bool belongsTo(const EchoPluginContext *) const;
    EchoUiPartRegistration *registration() const;
    Q_INVOKABLE EchoMusic::EchoPluginOperation *invoke(const QString &action,
                                                       const QVariantMap &arguments = {});
signals:
    void scrollPositionChanged();
    void scrollAtBottomChanged();
    void stateChanged();
    void modelContextChanged();
    void visualsChanged();
    void paletteChanged();
    void visibleChanged();
    void localSizeChanged();
    void geometryChanged();
    void structureChanged();
    void invalidated();
    void eventOccurred(const QString &event, const QVariantMap &payload);

private slots:
    void refreshPalette();
    void paletteColorChanged();

private:
    void watchPalette();
    using Change = void (EchoUiPartRef::*)();
    void publish(Change);
    void invalidate();
    void presentationChanged();
    void refreshStructure();
    QStringList structure() const;
    QStringList m_structure;
    QTransform m_transform;
    QRectF m_bounds;
    QSizeF m_size;
    bool m_visible = false, m_visibilityKnown = true, m_geometryKnown = true;
    QPointer<EchoPluginContext> m_scope;
    QPointer<EchoUiPartRegistry> m_registry;
    QPointer<EchoUiPartRegistration> m_part;
    QPointer<EchoUiContentFactory> m_content;
    QPointer<EchoUiPresentation> m_presentation;
    QString m_owner;
    QString m_id, m_role, m_key, m_surface, m_window;
    QStringList m_actions;
    QList<QMetaObject::Connection> m_paletteConnections;
    quint64 m_epoch = 0;
    bool m_replaceable = false, m_invalidated = false, m_geometryPending = false;
};
} // namespace EchoMusic
