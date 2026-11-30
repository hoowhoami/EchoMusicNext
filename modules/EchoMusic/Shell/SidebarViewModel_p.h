#pragma once
#include <QConcatenateTablesProxyModel>
#include <QHash>
#include <QPointer>
#include <QPersistentModelIndex>
#include <QVariantList>
#include <array>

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
    QVariantMap metrics() const;

private:
    SidebarLayoutModel &m_layout;
    QHash<QString, SidebarProjectionModel *> m_sections;
    struct PlaylistSection
    {
        QConcatenateTablesProxyModel *model;
        SidebarPlaylistProjection *rows;
        SidebarProjectionModel *status;
    };
    std::array<PlaylistSection, 2> m_playlists{};
    bool m_refreshQueued = false;
    void scheduleRefresh();
    void rebuild();
};
} // namespace EchoMusic
