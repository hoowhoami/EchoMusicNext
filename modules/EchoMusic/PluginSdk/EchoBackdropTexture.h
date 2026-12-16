#pragma once
#include "EchoPluginGraphics.h"
#include <QQuickItem>

namespace EchoMusic
{
class EchoBackdropSampler;
class EchoBackdropRoot;
class EchoItemObserver;
class BackdropProvider;

/// The item's geometry selects a local rectangle. Only a mounted presentation
/// can acquire a provider. The host owns the source item and its capture graph.
class EchoBackdropTexture : public QQuickItem
{
    Q_OBJECT
    QML_NAMED_ELEMENT(BackdropTexture)
    Q_PROPERTY(EchoMusic::EchoPluginGraphics *graphics READ graphics WRITE setGraphics NOTIFY
                   graphicsChanged)
    Q_PROPERTY(QQuickItem *texture READ texture NOTIFY textureChanged)
public:
    explicit EchoBackdropTexture(QQuickItem *parent = nullptr);
    ~EchoBackdropTexture() override;
    EchoPluginGraphics *graphics() const
    {
        return m_graphics;
    }
    void setGraphics(EchoPluginGraphics *);
    QQuickItem *texture() const;
    static void registerMount(EchoPluginContext *, QQuickItem *);
signals:
    void graphicsChanged();
    void textureChanged();

protected:
    void updatePolish() override;

private:
    void invalidate();
    void refresh();
    void clear();
    QPointer<EchoPluginGraphics> m_graphics;
    QPointer<EchoBackdropRoot> m_root;
    QPointer<BackdropProvider> m_provider;
    EchoBackdropSampler *m_sampler;
    QSharedPointer<EchoItemObserver> m_density;
    QMetaObject::Connection m_underlayChanged;
    QList<QMetaObject::Connection> m_connections;
    QObject m_callbacks;
};
} // namespace EchoMusic
