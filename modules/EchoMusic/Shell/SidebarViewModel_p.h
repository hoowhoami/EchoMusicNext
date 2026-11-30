#pragma once
#include <QConcatenateTablesProxyModel>
#include <QHash>
#include <QPointer>
#include <QPersistentModelIndex>
#include <QVariantList>

namespace EchoMusic
{
class SidebarLayoutModel;
class SidebarProjectionModel;
class SidebarPlaylistProjection;
// Native concatenation keeps the cloud playlist source virtual and makes every
// section, including playlists, participate in one scrolling presentation.
class SidebarViewModel final : public QConcatenateTablesProxyModel
{
public:
    explicit SidebarViewModel(SidebarLayoutModel &layout);
    void refresh();
    QPersistentModelIndex anchor(int row) const;
    int rowForAnchor(const QPersistentModelIndex &index) const;

private:
    SidebarLayoutModel &m_layout;
    QHash<QString, SidebarProjectionModel *> m_sections;
    QConcatenateTablesProxyModel *m_playlists;
    SidebarPlaylistProjection *m_playlistRows;
    SidebarProjectionModel *m_status;
    bool m_refreshQueued = false;
    void scheduleRefresh();
    void rebuild();
};
} // namespace EchoMusic
