#pragma once
#include <QAbstractListModel>
#include <QHash>
#include <QMatrix4x4>
#include <QRectF>
#include <QTimer>
#include <QtQml/qqmlregistration.h>
#include <array>

namespace EchoMusic
{
// The delegate pool follows the viewport. An address is a place on the wall,
// distinct from the queue entry it displays (even with a one-track queue).
class PhotoWallLayout : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QSizeF viewport MEMBER m_viewport NOTIFY inputChanged FINAL)
    Q_PROPERTY(QPointF pan MEMBER m_pan NOTIFY inputChanged FINAL)
    Q_PROPERTY(QPointF pointer MEMBER m_pointer NOTIFY inputChanged FINAL)
    Q_PROPERTY(qreal zoom MEMBER m_zoom NOTIFY inputChanged FINAL)
    Q_PROPERTY(qreal cardScale MEMBER m_cardScale NOTIFY inputChanged FINAL)
    Q_PROPERTY(qreal speed MEMBER m_speed NOTIFY inputChanged FINAL)
    Q_PROPERTY(int autoQuality READ autoQuality CONSTANT FINAL)
    Q_PROPERTY(int quality MEMBER m_quality NOTIFY qualityChanged FINAL)
    Q_PROPERTY(int songs MEMBER m_songs NOTIFY inputChanged FINAL)
    Q_PROPERTY(int current MEMBER m_current NOTIFY inputChanged FINAL)
    Q_PROPERTY(int pageSize MEMBER m_pageSize NOTIFY inputChanged FINAL)
    Q_PROPERTY(bool animate MEMBER m_animate NOTIFY inputChanged FINAL)
    Q_PROPERTY(bool compact READ compact NOTIFY modeChanged FINAL)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged FINAL)
    Q_PROPERTY(QRectF focusRect READ focusRect NOTIFY focusRectChanged FINAL)
    Q_PROPERTY(int selection READ selection NOTIFY selectionChanged FINAL)
    Q_PROPERTY(QMatrix4x4 projection READ projection NOTIFY projectionChanged FINAL)
    Q_PROPERTY(QMatrix4x4 cardTransform READ cardTransform NOTIFY cardTransformChanged FINAL)
    Q_PROPERTY(qreal cardRadius READ cardRadius NOTIFY cardUnitChanged FINAL)
    Q_PROPERTY(QList<int> pages READ pages NOTIFY pagesChanged FINAL)
public:
    explicit PhotoWallLayout(QObject *parent = nullptr);
    int rowCount(const QModelIndex &parent = {}) const override;
    QHash<int, QByteArray> roleNames() const override;
    QVariant data(const QModelIndex &index, int role) const override;
    int autoQuality() const;
    bool compact() const
    {
        return m_compact;
    }
    bool busy() const
    {
        return m_busy;
    }
    QRectF focusRect() const
    {
        return m_focusRect;
    }
    int selection() const
    {
        return m_selection;
    }
    QMatrix4x4 projection() const
    {
        return m_projection;
    }
    QMatrix4x4 cardTransform() const
    {
        return m_cardTransform;
    }
    qreal cardRadius() const
    {
        return CornerRadius * m_cardUnit;
    }
    QList<int> pages() const
    {
        return m_pages;
    }
    Q_INVOKABLE void advance(qreal seconds);
    Q_INVOKABLE void focusCard(QPoint address);
    Q_INVOKABLE void toggleMode();
    Q_INVOKABLE void home();
    Q_INVOKABLE QVariantMap hit(QPointF point) const;
    Q_INVOKABLE QPointF unproject(QPointF point) const;
signals:
    void inputChanged();
    void qualityChanged();
    void modeChanged();
    void selectionChanged();
    void focusRectChanged();
    void projectionChanged();
    void cardTransformChanged();
    void cardUnitChanged();
    void busyChanged();
    void pagesChanged();

private:
    struct Tile
    {
        QPoint address;
        QRectF box;
        int song = -1;
        bool selected = false;
        bool hovered = false;
        QRectF bounds; // Delegate coordinates before the shared card transform.
        qreal posterEdge = 0;
    };
    enum Role
    {
        Box = Qt::UserRole + 1,
        Address,
        Song,
        Selected,
        Hovered,
        PosterEdge
    };
    void changeMode(QPoint anchor, bool compact, bool inPlace);
    void publish(QList<Tile> &tiles);
    qreal updateCardTransform(QPointF center, qreal extent, qreal unit);
    int songAt(QPoint address) const;
    static constexpr int Columns = 36;
    static constexpr qreal CornerRadius = 14;
    QSizeF m_viewport;
    QPointF m_pan, m_pointer{-1, -1}, m_tilt;
    qreal m_zoom = 1, m_cardScale = 1, m_speed = 1;
    int m_quality = 3, m_songs = 0, m_current = 0, m_pageSize = 48, m_step = 12;
    bool m_animate = false, m_compact = true, m_busy = false;
    int m_selection = 0, m_hoverLane = -1;
    int m_lastCount = -1, m_lastCurrent = -1, m_origin = 0;
    QPoint m_anchor, m_playing;
    bool m_settling = false;
    qreal m_anchorPhase = 0, m_transition = 1, m_flat = 1, m_fromFlat = 1;
    QPointF m_displacement, m_lastPan, m_prefetch;
    std::array<qreal, Columns> m_phase{};
    QRectF m_focusRect;
    QMatrix4x4 m_projection, m_cardTransform;
    QTimer m_settleCards;
    qreal m_referenceExtent = 0, m_lastExtent = 0, m_cardUnit = 1, m_lastCardScale = 0;
    QList<Tile> m_tiles;
    QHash<QPoint, QRectF> m_previous;
    QList<int> m_pages;
};
} // namespace EchoMusic
