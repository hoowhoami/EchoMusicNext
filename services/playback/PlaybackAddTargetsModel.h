#pragma once
#include <QAbstractListModel>

namespace EchoMusic
{
class PlaybackLibraryActions;
class SettingsStore;
/// Presentation rows borrow target indices from the action owner. Headers remain
/// available when collapsed; selection and writes always use the original model.
class PlaybackAddTargetsModel final : public QAbstractListModel
{
public:
    PlaybackAddTargetsModel(PlaybackLibraryActions &source, SettingsStore &settings);
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
    bool playlistsCollapsed() const
    {
        return m_playlistsCollapsed;
    }
    void toggleSection(const QString &section);

private:
    enum Role
    {
        SectionHeader = Qt::UserRole + 100,
        SourceRow,
        SectionCollapsed
    };
    void rebuild();
    PlaybackLibraryActions &m_source;
    SettingsStore &m_settings;
    // A header encodes the first source row as -row-1, target rows use row.
    QList<int> m_rows;
    bool m_queuesCollapsed = false, m_playlistsCollapsed = false;
};
} // namespace EchoMusic
