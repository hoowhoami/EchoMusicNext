#pragma once
#include "PlaybackService.h"
#include <QAbstractListModel>
#include <QBitArray>
#include <QPointer>
#include <QtQml/qqmlregistration.h>

namespace EchoMusic
{
// One selection per dialog. Only source indices and selection bits survive scrolling.
class LyricCopyModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(bool hasLines READ hasLines NOTIFY selectionChanged)
    Q_PROPERTY(int selectedCount READ selectedCount NOTIFY selectionChanged)
    Q_PROPERTY(int currentRow READ currentRow NOTIFY currentRowChanged)
    Q_PROPERTY(bool translation MEMBER m_translation NOTIFY modeChanged)
    Q_PROPERTY(bool romanization MEMBER m_romanization NOTIFY modeChanged)
public:
    explicit LyricCopyModel(QObject *parent = nullptr);
    int rowCount(const QModelIndex &parent = {}) const override
    {
        return parent.isValid() ? 0 : int(m_rows.size());
    }
    QHash<int, QByteArray> roleNames() const override;
    QVariant data(const QModelIndex &index, int role) const override;
    bool hasLines() const
    {
        return !m_rows.isEmpty();
    }
    int selectedCount() const
    {
        return m_count;
    }
    int currentRow() const;
    Q_INVOKABLE void start(EchoMusic::PlaybackService *playback);
    Q_INVOKABLE void selectCurrent();
    Q_INVOKABLE void toggleAll();
    Q_INVOKABLE void toggle(int row);
    Q_INVOKABLE bool copy();
    Q_INVOKABLE bool copyAll();
signals:
    void selectionChanged();
    void currentRowChanged();
    void modeChanged();

private:
    enum Role
    {
        Parts = Qt::UserRole + 1,
        Selected
    };
    void rebuild();
    void selectRange(int first, int last, bool selected);
    bool copyLines(bool all);
    QStringList parts(int row) const;
    QPointer<PlaybackService> m_playback;
    QList<int> m_rows;
    QBitArray m_selected;
    int m_count = 0;
    int m_anchor = -1;
    bool m_translation = false;
    bool m_romanization = false;
    bool m_pending = false;
};
} // namespace EchoMusic
