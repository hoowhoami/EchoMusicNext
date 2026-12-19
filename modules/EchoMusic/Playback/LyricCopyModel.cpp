#include "LyricCopyModel.h"
#include <QClipboard>
#include <QGuiApplication>
#include <algorithm>

namespace EchoMusic
{
LyricCopyModel::LyricCopyModel(QObject *parent) : QAbstractListModel(parent)
{
    connect(this, &LyricCopyModel::modeChanged, this, [this] {
        if (rowCount())
            emit dataChanged(index(0), index(rowCount() - 1), {Parts});
    });
}
QHash<int, QByteArray> LyricCopyModel::roleNames() const
{
    return {{Parts, "parts"}, {Selected, "selected"}};
}
QVariant LyricCopyModel::data(const QModelIndex &i, int role) const
{
    if (!i.isValid() || i.row() >= rowCount() || !m_playback)
        return {};
    if (role == Selected)
        return m_selected.testBit(i.row());
    if (role == Parts)
        return parts(i.row());
    return {};
}
QStringList LyricCopyModel::parts(int row) const
{
    const auto *lyrics = m_playback->lyrics();
    return lyrics->copyPartsAt(m_rows.at(row), m_translation && lyrics->hasTranslation(),
                               m_romanization && lyrics->hasRomanization());
}
void LyricCopyModel::start(PlaybackService *playback)
{
    if (!playback)
        return;
    if (!m_playback) {
        m_playback = playback;
        auto *lyrics = playback->lyrics();
        connect(lyrics, &LyricModel::currentChanged, this, &LyricCopyModel::currentRowChanged);
        // Publishing can reset the model twice before restoring the playhead.
        // Wait for the completed presentation, never follow ordinary clock ticks.
        connect(lyrics, &LyricModel::modelReset, this, [this] {
            if (m_pending)
                return;
            m_pending = true;
            QMetaObject::invokeMethod(this, &LyricCopyModel::rebuild, Qt::QueuedConnection);
        });
    }
    m_translation =
        playback->lyrics()->hasTranslation() && playback->lyricText()->wantTranslation();
    m_romanization =
        playback->lyrics()->hasRomanization() && playback->lyricText()->wantRomanization();
    emit modeChanged();
    rebuild();
}
void LyricCopyModel::rebuild()
{
    if (!m_playback)
        return;
    m_pending = false;
    beginResetModel();
    m_rows.clear();
    const auto *lyrics = m_playback->lyrics();
    for (int row = 0; row < lyrics->rowCount(); ++row)
        if (!lyrics->copyPartsAt(row, false, false).isEmpty())
            m_rows.append(row);
    m_selected = QBitArray(rowCount());
    m_anchor = currentRow();
    m_count = m_anchor >= 0 ? 1 : 0;
    if (m_count)
        m_selected.setBit(m_anchor);
    endResetModel();
    emit currentRowChanged();
    emit selectionChanged();
}
int LyricCopyModel::currentRow() const
{
    if (!m_playback)
        return -1;
    const int current = m_playback->lyrics()->currentIndex();
    const auto it = std::lower_bound(m_rows.cbegin(), m_rows.cend(), current);
    return it != m_rows.cend() && *it == current ? int(it - m_rows.cbegin()) : -1;
}
void LyricCopyModel::selectCurrent()
{
    const int row = currentRow();
    if (row < 0)
        return;
    m_anchor = row;
    m_selected.fill(false);
    m_selected.setBit(row);
    m_count = 1;
    emit dataChanged(index(0), index(rowCount() - 1), {Selected});
    emit selectionChanged();
}
void LyricCopyModel::toggleAll()
{
    m_anchor = -1;
    if (rowCount())
        selectRange(0, rowCount() - 1, m_count != rowCount());
}
void LyricCopyModel::toggle(int row)
{
    if (row < 0 || row >= rowCount())
        return;
    if (m_anchor < 0 || !(QGuiApplication::keyboardModifiers() & Qt::ShiftModifier))
        m_anchor = row;
    selectRange(std::min(row, m_anchor), std::max(row, m_anchor), !m_selected.testBit(row));
}
void LyricCopyModel::selectRange(int first, int last, bool selected)
{
    for (int i = first; i <= last; ++i) {
        if (m_selected.testBit(i) == selected)
            continue;
        m_selected.setBit(i, selected);
        m_count += selected ? 1 : -1;
    }
    emit dataChanged(index(first), index(last), {Selected});
    emit selectionChanged();
}
bool LyricCopyModel::copy()
{
    return copyLines(false);
}
bool LyricCopyModel::copyAll()
{
    return copyLines(true);
}
bool LyricCopyModel::copyLines(bool all)
{
    const int count = all ? rowCount() : m_count;
    if (!m_playback || m_pending || !count)
        return false;
    QStringList lines;
    for (int i = 0; i < rowCount(); ++i)
        if (all || m_selected.testBit(i))
            lines.append(parts(i));
    const auto text = lines.join('\n');
    auto *clipboard = QGuiApplication::clipboard();
    if (clipboard && !text.isEmpty()) {
        clipboard->setText(text);
        if (clipboard->text() == text) {
            emit m_playback->notice(tr("已复制 %1 行歌词").arg(count), 1);
            return true;
        }
    }
    emit m_playback->notice(tr("复制歌词失败"), 3);
    return false;
}
} // namespace EchoMusic
