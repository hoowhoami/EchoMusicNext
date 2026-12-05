#include "PlaybackAddTargetsModel.h"
#include "PlaybackLibraryActions.h"
#include "SettingsKeys.h"
#include "SettingsStore.h"

namespace EchoMusic
{
PlaybackAddTargetsModel::PlaybackAddTargetsModel(PlaybackLibraryActions &source,
                                                 SettingsStore &settings)
    : QAbstractListModel(&source), m_source(source), m_settings(settings),
      m_queuesCollapsed(
          settings.value(SettingsKeys::Playback::AddToQueuesCollapsed, false).toBool()),
      m_playlistsCollapsed(
          settings.value(SettingsKeys::Playback::AddToPlaylistsCollapsed, false).toBool())
{
    connect(&source, &QAbstractItemModel::modelReset, this, &PlaybackAddTargetsModel::rebuild);
    connect(&source, &QAbstractItemModel::dataChanged, this, [this] {
        if (!m_rows.isEmpty())
            emit dataChanged(index(0), index(m_rows.size() - 1));
    });
}
int PlaybackAddTargetsModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_rows.size();
}
QHash<int, QByteArray> PlaybackAddTargetsModel::roleNames() const
{
    auto roles = m_source.roleNames();
    roles.insert(SectionHeader, "sectionHeader");
    roles.insert(SourceRow, "sourceRow");
    roles.insert(SectionCollapsed, "sectionCollapsed");
    return roles;
}
QVariant PlaybackAddTargetsModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size())
        return {};
    const int entry = m_rows[index.row()];
    const bool header = entry < 0;
    const int row = header ? -entry - 1 : entry;
    const auto &target = m_source.m_targets[row];
    const bool queue = target.key.startsWith("queue/");
    switch (role) {
    case SectionHeader:
        return header;
    case SourceRow:
        return header ? -1 : row;
    case SectionCollapsed:
        return queue ? m_queuesCollapsed : m_playlistsCollapsed;
    case PlaybackLibraryActions::TargetKey:
        if (header)
            return queue ? QStringLiteral("queues") : QStringLiteral("playlists");
        break;
    case PlaybackLibraryActions::TargetTitle:
        if (header)
            return target.section;
        break;
    }
    return m_source.data(m_source.index(row), role);
}
void PlaybackAddTargetsModel::rebuild()
{
    beginResetModel();
    m_rows.clear();
    QString previousSection;
    for (int row = 0; row < m_source.m_targets.size(); ++row) {
        const auto &target = m_source.m_targets[row];
        if (target.section != previousSection)
            m_rows.append(-row - 1);
        previousSection = target.section;
        const bool collapsed =
            target.key.startsWith("queue/") ? m_queuesCollapsed : m_playlistsCollapsed;
        if (!collapsed)
            m_rows.append(row);
    }
    endResetModel();
}
void PlaybackAddTargetsModel::toggleSection(const QString &section)
{
    if (section != "queues" && section != "playlists")
        return;
    auto &collapsed = section == "queues" ? m_queuesCollapsed : m_playlistsCollapsed;
    collapsed = !collapsed;
    m_settings.setValue(section == "queues" ? SettingsKeys::Playback::AddToQueuesCollapsed
                                            : SettingsKeys::Playback::AddToPlaylistsCollapsed,
                        collapsed);
    // Keep the header delegate, keyboard focus and neighbouring group intact.
    for (int header = 0; header < m_rows.size(); ++header) {
        if (m_rows[header] >= 0)
            continue;
        const int first = -m_rows[header] - 1;
        const auto &target = m_source.m_targets[first];
        if (target.key.startsWith("queue/") != (section == "queues"))
            continue;
        int count = 0;
        while (first + count < m_source.m_targets.size() &&
               m_source.m_targets[first + count].section == target.section)
            ++count;
        if (collapsed) {
            beginRemoveRows({}, header + 1, header + count);
            m_rows.remove(header + 1, count);
            endRemoveRows();
        } else {
            beginInsertRows({}, header + 1, header + count);
            for (int row = 0; row < count; ++row)
                m_rows.insert(header + 1 + row, first + row);
            endInsertRows();
        }
        emit dataChanged(index(header), index(header), {SectionCollapsed});
        break;
    }
}
} // namespace EchoMusic
