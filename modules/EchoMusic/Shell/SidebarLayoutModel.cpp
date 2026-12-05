#include "SettingsKeys.h"
#include "SidebarLayoutModel.h"
#include "SidebarProjectionModel_p.h"
#include "SidebarViewModel_p.h"
#include "LibraryController.h"
#include <algorithm>
#include <utility>
#include <QTimer>
#include <QJsonDocument>
#include <QJsonObject>
namespace EchoMusic
{
SidebarLayoutModel::SidebarLayoutModel(EchoMusic::SettingsStore &preferences, QObject *parent)
    : QAbstractListModel(parent), m_preferences(preferences)
{
    // Exclude entries already represented by common navigation.
    // Only these three catalog entries belong in the visible menu.
    m_entries = {{"favorites", tr("我最喜爱"), "heart", "library"},
                 {"cloud", tr("音乐云盘"), "cloud", "library"},
                 {"history", tr("播放历史"), "clock", "library"}};
    m_shortcutCatalog = {{"home", tr("歌曲推荐"), "sparkles", {}},
                         {"explore", tr("推荐歌单"), "compass", {}},
                         {"playlist-categories", tr("分类歌单"), "list", {}},
                         {"discover-flow", tr("概念免费听"), "gift", {}},
                         {"new-song", tr("新歌速递"), "vinyl", {}},
                         {"personal-fm", tr("私人 FM"), "radio", {}},
                         {"recommend", tr("每日推荐"), "calendar", {}},
                         {"ranking", tr("排行榜"), "trophy", {}},
                         {"artist-recommendations", tr("歌手推荐"), "users", {}},
                         {"purchased", tr("已购音乐"), "shopping-bag", {}},
                         {"listen-together", tr("一起听"), "headphones", {}}};
    const auto savedResources =
        QJsonDocument::fromJson(
            preferences.value(SettingsKeys::Sidebar::ResourceCards).toByteArray())
            .array();
    for (const auto &value : savedResources) {
        const auto entry = value.toObject().toVariantMap();
        const auto key = entry.value("key").toString();
        const auto route = entry.value("route").toString();
        if ((route == "artist-detail" || route == "playlist-detail") &&
            !entry.value("resourceId").toString().isEmpty() &&
            key == route + ":" + entry.value("resourceId").toString())
            m_resources.insert(key, entry);
    }
    m_groupOrder = preferences.value(SettingsKeys::Sidebar::GroupOrder).toStringList();
    m_hidden = preferences.value(EchoMusic::SettingsKeys::Sidebar::HiddenEntries).toStringList();
    m_hiddenGroups =
        preferences.value(EchoMusic::SettingsKeys::Sidebar::HiddenGroups).toStringList();
    const auto order =
        preferences.value(EchoMusic::SettingsKeys::Sidebar::EntryOrder).toStringList();
    m_pluginOrder = order;
    m_collapsedGroups =
        preferences.value(EchoMusic::SettingsKeys::Sidebar::CollapsedPluginGroups).toStringList();
    for (auto *keys : {&m_hiddenGroups, &m_collapsedGroups}) {
        if (keys->removeOne("playlists")) {
            for (const auto &key : {QString("playlists-owned"), QString("playlists-collected")})
                if (!keys->contains(key))
                    keys->append(key);
        }
    }
    // Ignore removed/unknown entries and append newly introduced entries in their
    // source order. Reordering never permits one entry to leave its group.
    std::stable_sort(m_entries.begin(), m_entries.end(), [&order](const Entry &a, const Entry &b) {
        const int ai = order.indexOf(a.key), bi = order.indexOf(b.key);
        return (ai < 0 ? order.size() : ai) < (bi < 0 ? order.size() : bi);
    });
    const auto pins =
        preferences
            .value(EchoMusic::SettingsKeys::Sidebar::Shortcuts, QStringList{"home", "explore"})
            .toStringList();
    for (const auto &savedKey : pins) {
        const auto key = savedKey == "free-listen" ? QStringLiteral("discover-flow") : savedKey;
        if (key.size() <= 256 && !m_pinned.contains(key))
            m_pinned.append(key);
    }
    if (pins.contains("free-listen"))
        preferences.setValue(SettingsKeys::Sidebar::Shortcuts, m_pinned);
    if (m_pinned.isEmpty())
        m_pinned = {"home"};
    m_sidebarView = new SidebarViewModel(*this);
    m_navigation = new SidebarProjectionModel({}, this, true);
    m_shortcuts = new SidebarProjectionModel(shortcuts(), this);
    connect(this, &SidebarLayoutModel::changed, this, &SidebarLayoutModel::refreshSectionModel);
    refreshSectionModel();
}
int SidebarLayoutModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_entries.size());
}
QVariant SidebarLayoutModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_entries.size())
        return {};
    const auto &e = m_entries.at(index.row());
    switch (role) {
    case Key:
        return e.key;
    case Title:
        return e.title;
    case Glyph:
        return e.glyph;
    case Group:
        return e.group;
    case Hidden:
        return m_hidden.contains(e.key);
    case Pinned:
        return m_pinned.contains(e.key);
    default:
        return {};
    }
}
QHash<int, QByteArray> SidebarLayoutModel::roleNames() const
{
    return {{Key, "entryKey"},     {Title, "entryTitle"},   {Glyph, "entryGlyph"},
            {Group, "entryGroup"}, {Hidden, "entryHidden"}, {Pinned, "entryPinned"}};
}
QVariantMap SidebarLayoutModel::describe(const Entry &e) const
{
    return {{"key", e.key},
            {"title", e.title},
            // Preference keys follow EchoMusic; route names follow RouteController.
            {"route", e.key == "recommend" ? QStringLiteral("recommend-songs") : e.key},
            {"glyph", e.glyph},
            {"hidden", m_hidden.contains(e.key)}};
}
bool SidebarLayoutModel::groupCollapsed(const QString &key) const
{
    return m_collapsedGroups.contains(key);
}
void SidebarLayoutModel::setRailMode(bool enabled)
{
    if (m_railMode == enabled)
        return;
    m_railMode = enabled;
    refreshSectionModel();
    emit railModeChanged();
}
QVariantList SidebarLayoutModel::sections() const
{
    QVariantList result;
    for (const auto &key : {QStringLiteral("library")}) {
        QVariantList items;
        for (const auto &e : m_entries)
            if (e.group == key)
                items.append(describe(e));
        result.append(QVariantMap{{"key", key},
                                  {"title", tr("我的音乐")},
                                  {"glyph", "music"},
                                  {"cover", ""},
                                  {"collapsed", m_collapsedGroups.contains(key)},
                                  {"hidden", m_hiddenGroups.contains(key)},
                                  {"items", items}});
    }
    addPluginSections(result);
    auto pinned = m_defaultPlaylistEntries;
    for (auto &value : pinned) {
        auto entry = value.toMap();
        entry.insert("hidden", m_hidden.contains(entry.value("key").toString()));
        value = entry;
    }
    for (int tab = 0; tab < 2; ++tab) {
        const auto key = tab == 0 ? QString("playlists-owned") : QString("playlists-collected");
        result.append(QVariantMap{{"key", key},
                                  {"title", tab == 0 ? tr("自建歌单") : tr("收藏歌单")},
                                  {"glyph", tab == 0 ? "playlist-add" : "heart"},
                                  {"playlistTab", tab},
                                  {"collapsed", m_collapsedGroups.contains(key)},
                                  {"hidden", m_hiddenGroups.contains(key)},
                                  {"items", tab == 0 ? pinned : QVariantList{}}});
    }
    return result;
}
QVariantList SidebarLayoutModel::groups() const
{
    auto result = sections();
    auto common = shortcuts();
    for (auto &value : common) {
        auto entry = value.toMap();
        entry.insert("common", true);
        entry.insert("removable", common.size() > 1);
        value = entry;
    }
    result.prepend(QVariantMap{{"key", "shortcuts"},
                               {"title", tr("常用功能")},
                               {"glyph", "sparkles"},
                               {"hidden", m_hiddenGroups.contains("shortcuts")},
                               {"collapsed", groupCollapsed("shortcuts")},
                               {"items", common}});
    std::stable_sort(result.begin(), result.end(), [this](const auto &a, const auto &b) {
        const auto ai = m_groupOrder.indexOf(a.toMap().value("key").toString());
        const auto bi = m_groupOrder.indexOf(b.toMap().value("key").toString());
        return (ai < 0 ? m_groupOrder.size() : ai) < (bi < 0 ? m_groupOrder.size() : bi);
    });
    return result;
}
QAbstractItemModel *SidebarLayoutModel::sidebarModel() const
{
    return m_sidebarView;
}
QVariantMap SidebarLayoutModel::sidebarMetrics() const
{
    return m_sidebarView->metrics();
}
QVariant SidebarLayoutModel::sidebarAnchor(int row) const
{
    return QVariant::fromValue(m_sidebarView->anchor(row));
}
int SidebarLayoutModel::sidebarAnchorRow(const QVariant &anchor) const
{
    return m_sidebarView->rowForAnchor(anchor.value<QPersistentModelIndex>());
}
namespace
{
QVariantList editorEntries(QAbstractItemModel *source, bool hidden)
{
    QVariantList result;
    if (!source)
        return result;
    for (int row = 0; row < source->rowCount(); ++row) {
        const auto entry = source->data(source->index(row, 0), Qt::UserRole + 1).toMap();
        if (entry.value("providerVisible", true).toBool() &&
            entry.value("hidden").toBool() == hidden)
            result.append(entry);
    }
    return result;
}
} // namespace
QAbstractItemModel *SidebarLayoutModel::defaultPlaylistModel()
{
    sectionModel();
    return m_playlistItems;
}
QAbstractItemModel *SidebarLayoutModel::groupLayoutModel()
{
    sectionModel();
    if (!m_groupLayout)
        m_groupLayout = new SidebarProjectionModel(groups(), this, true);
    return m_groupLayout;
}
QAbstractItemModel *SidebarLayoutModel::groupItems(const QString &key, bool hidden)
{
    sectionModel();
    auto *source = key == "library"           ? m_menuItems
                   : key == "playlists-owned" ? m_playlistItems
                                              : m_pluginSectionModels.value(key);
    if (!source)
        return nullptr;
    auto &projections = hidden ? m_hiddenGroupItems : m_visibleGroupItems;
    auto *&projection = projections[key];
    if (!projection)
        projection = new SidebarProjectionModel(editorEntries(source, hidden), this, true);
    return projection;
}
void SidebarLayoutModel::moveGroupBefore(const QString &key, const QString &before, bool after)
{
    QStringList order = m_groupOrder;
    const auto current = groups();
    if (std::none_of(current.cbegin(), current.cend(),
                     [&](const auto &value) { return value.toMap().value("key") == key; }) ||
        std::none_of(current.cbegin(), current.cend(),
                     [&](const auto &value) { return value.toMap().value("key") == before; }))
        return;
    for (const auto &value : current) {
        const auto group = value.toMap().value("key").toString();
        if (!order.contains(group))
            order.append(group);
    }
    const auto from = order.indexOf(key), to = order.indexOf(before);
    if (from < 0 || to < 0 || from == to)
        return;
    order.removeAt(from);
    order.insert(qBound(0, to + (after ? 1 : 0) - (from < to ? 1 : 0), order.size()), key);
    for (const auto &retained : m_groupOrder)
        if (!order.contains(retained))
            order.append(retained);
    m_groupOrder = order;
    save();
}
void SidebarLayoutModel::restoreGroups()
{
    m_groupOrder.clear();
    m_hiddenGroups.clear();
    m_collapsedGroups.clear();
    save();
}
void SidebarLayoutModel::restoreGroup(const QString &key)
{
    if (key == "shortcuts") {
        restoreShortcuts();
        return;
    }
    if (key == "library") {
        beginResetModel();
        const QStringList order{"favorites", "cloud", "history"};
        std::stable_sort(m_entries.begin(), m_entries.end(),
                         [&order](const auto &a, const auto &b) {
                             return order.indexOf(a.key) < order.indexOf(b.key);
                         });
    }
    for (const auto &group : groups())
        if (group.toMap().value("key").toString() == key)
            for (const auto &value : group.toMap().value("items").toList()) {
                const auto entry = value.toMap().value("key").toString();
                m_hidden.removeAll(entry);
                m_pluginOrder.removeAll(entry);
            }
    if (key == "library")
        endResetModel();
    save();
}
QAbstractItemModel *SidebarLayoutModel::sectionModel()
{
    // Data projections are first requested by the actual editor instance;
    // they contain no UI, images, popup resources or writable preferences.
    if (!m_sections) {
        m_menuItems = new SidebarProjectionModel({}, this, true);
        m_playlistItems = new SidebarProjectionModel({}, this, true);
        m_sections = new SidebarProjectionModel({}, this, true);
        refreshSectionModel();
    }
    return m_sections;
}
void SidebarLayoutModel::refreshSectionModel()
{
    QVariantList navigation;
    for (const auto &value : sections()) {
        const auto section = value.toMap();
        const auto key = section.value("key").toString();
        if (section.contains("playlistTab") || section.value("hidden").toBool())
            continue;
        navigation.append(QVariantMap{{"key", "section:" + key},
                                      {"section", key},
                                      {"heading", true},
                                      {"title", section.value("title")},
                                      {"collapsible", section.value("collapsible", true)},
                                      {"collapsed", m_collapsedGroups.contains(key)}});
        if (!m_railMode && m_collapsedGroups.contains(key))
            continue;
        for (const auto &item : section.value("items").toList())
            if (!item.toMap().value("hidden").toBool())
                navigation.append(item);
    }
    static_cast<SidebarProjectionModel *>(m_navigation)->reconcile(navigation);
    static_cast<SidebarProjectionModel *>(m_shortcuts)->reconcile(shortcuts());
    m_sidebarView->refresh();
    if (!m_sections)
        return;
    QVariantList rows;
    const auto editorSections = groups();
    for (const auto &value : editorSections) {
        auto section = value.toMap();
        const auto entries = section.take("items").toList();
        const auto sectionKey = section.value("key").toString();
        QAbstractItemModel *projection = sectionKey == "library" ? m_menuItems
                                         : sectionKey == "playlists-owned"
                                             ? m_playlistItems
                                             : m_pluginSectionModels.value(sectionKey);
        if (!projection) {
            projection = new SidebarProjectionModel({}, this, true);
            m_pluginSectionModels.insert(sectionKey, projection);
        }
        auto *items = static_cast<SidebarProjectionModel *>(projection);
        items->reconcile(entries);
        if (auto *visible = m_visibleGroupItems.value(sectionKey))
            static_cast<SidebarProjectionModel *>(visible)->reconcile(editorEntries(items, false));
        if (auto *hidden = m_hiddenGroupItems.value(sectionKey))
            static_cast<SidebarProjectionModel *>(hidden)->reconcile(editorEntries(items, true));
        const auto first = entries.isEmpty() ? QVariantMap{} : entries.first().toMap();
        section.insert("items", QVariant::fromValue<QAbstractItemModel *>(items));
        section.insert("itemCount", entries.size());
        section.insert("visibleCount",
                       std::count_if(entries.cbegin(), entries.cend(), [](const QVariant &entry) {
                           return !entry.toMap()["hidden"].toBool();
                       }));
        // Explicit category artwork stays independent of its first child.
        section.insert("glyph", section.value("glyph", first.value("glyph", "playlist-add")));
        section.insert("cover", section.value("cover", first.value("cover", "")));
        rows.append(section);
    }
    static_cast<SidebarProjectionModel *>(m_sections)->reconcile(rows);
    if (m_groupLayout)
        static_cast<SidebarProjectionModel *>(m_groupLayout)->reconcile(editorSections);
    QSet<QString> retained;
    for (const auto &row : rows)
        retained.insert(row.toMap().value("key").toString());
    for (const auto &key : m_pluginSectionModels.keys())
        if (!retained.contains(key)) {
            if (auto *visible = m_visibleGroupItems.take(key))
                visible->deleteLater();
            if (auto *hidden = m_hiddenGroupItems.take(key))
                hidden->deleteLater();
            auto *obsolete = m_pluginSectionModels.take(key);
            obsolete->deleteLater();
        }
}
QVariantList SidebarLayoutModel::shortcuts() const
{
    QVariantList result;
    const auto plugins = pluginEntries(true);
    for (const auto &key : m_pinned) {
        if (m_resources.contains(key))
            result.append(resolveResource(m_resources.value(key)));
        for (const auto &e : m_shortcutCatalog)
            if (e.key == key)
                result.append(describe(e));
        for (const auto &e : plugins)
            if (e.toMap().value("key") == key && !e.toMap().value("hidden").toBool())
                result.append(e);
    }
    if (result.isEmpty() && !m_shortcutCatalog.isEmpty())
        result.append(describe(m_shortcutCatalog.first()));
    return result;
}
QString SidebarLayoutModel::homeRoute() const
{
    for (const auto &value : shortcuts()) {
        const auto route = value.toMap().value("route").toString();
        if (!route.isEmpty())
            return route;
    }
    return QStringLiteral("home");
}
bool SidebarLayoutModel::beginShortcutDrag(const QString &key)
{
    if (!m_dragKey.isEmpty() || !m_pinned.contains(key))
        return false;
    m_dragKey = key;
    m_dragOriginal = m_pinned;
    return true;
}
void SidebarLayoutModel::previewShortcutMove(const QString &key, const QString &target)
{
    if (key != m_dragKey)
        return;
    const int from = m_pinned.indexOf(key), to = m_pinned.indexOf(target);
    if (from < 0 || to < 0 || from == to)
        return;
    m_pinned.move(from, to);
    static_cast<SidebarProjectionModel *>(m_shortcuts)->reconcile(shortcuts());
    emit changed();
}
void SidebarLayoutModel::endShortcutDrag(bool commit)
{
    if (m_dragKey.isEmpty())
        return;
    const auto original = std::exchange(m_dragOriginal, {});
    m_dragKey.clear();
    if (!commit) {
        m_pinned = original;
        static_cast<SidebarProjectionModel *>(m_shortcuts)->reconcile(shortcuts());
        emit changed();
    } else if (m_pinned != original) {
        save();
    }
}
QVariantList SidebarLayoutModel::shortcutCatalog() const
{
    QVariantList result;
    for (const auto &e : m_shortcutCatalog) {
        auto entry = describe(e);
        entry.insert("pinned", m_pinned.contains(e.key));
        result.append(entry);
    }
    for (const auto &value : pluginEntries(true)) {
        auto entry = value.toMap();
        entry["pinned"] = m_pinned.contains(entry.value("key").toString());
        if (!entry.value("hidden").toBool())
            result.append(entry);
    }
    return result;
}
void SidebarLayoutModel::save()
{
    static_cast<SidebarProjectionModel *>(m_shortcuts)->reconcile(shortcuts());
    QStringList order = m_pluginOrder;
    for (const auto &entry : m_entries)
        if (!order.contains(entry.key))
            order.append(entry.key);
    m_preferences.setValue(SettingsKeys::Sidebar::GroupOrder, m_groupOrder);
    m_preferences.setValue(EchoMusic::SettingsKeys::Sidebar::EntryOrder, order);
    m_preferences.setValue(EchoMusic::SettingsKeys::Sidebar::CollapsedPluginGroups,
                           m_collapsedGroups);
    m_preferences.setValue(EchoMusic::SettingsKeys::Sidebar::HiddenEntries, m_hidden);
    m_preferences.setValue(EchoMusic::SettingsKeys::Sidebar::HiddenGroups, m_hiddenGroups);
    // Other layout preferences may save during a drag. Never persist a preview.
    m_preferences.setValue(EchoMusic::SettingsKeys::Sidebar::Shortcuts,
                           m_dragKey.isEmpty() ? m_pinned : m_dragOriginal);
    applyPlaylistVisibility();
    emit changed();
}
void SidebarLayoutModel::toggleHidden(const QString &key)
{
    if (isPlugin(key)) {
        if (!m_hidden.removeOne(key))
            m_hidden.append(key);
        save();
        return;
    }
    if (key == "playlist:created:default" || key == "playlist:created:liked") {
        if (!m_hidden.removeOne(key))
            m_hidden.append(key);
        save();
        return;
    }

    for (int i = 0; i < m_entries.size(); ++i)
        if (m_entries.at(i).key == key) {
            if (!m_hidden.removeOne(key))
                m_hidden.append(key);
            emit dataChanged(index(i), index(i), {Hidden});
            save();
            return;
        }
}
void SidebarLayoutModel::toggleGroup(const QString &key)
{
    if (key != "shortcuts" && key != "library" && key != "playlists-owned" &&
        key != "playlists-collected" &&
        std::none_of(m_plugins.cbegin(), m_plugins.cend(),
                     [&](const auto &e) { return e.values.value("section") == key; }))
        return;
    if (!m_hiddenGroups.removeOne(key))
        m_hiddenGroups.append(key);
    save();
}
void SidebarLayoutModel::toggleShortcut(const QString &key)
{
    endShortcutDrag(false);
    const auto resource = resourceEntry(key);
    if (!isPlugin(key) && resource.isEmpty() &&
        std::none_of(m_shortcutCatalog.cbegin(), m_shortcutCatalog.cend(),
                     [&key](const Entry &e) { return e.key == key; }))
        return;
    if (m_pinned.contains(key)) {
        if (shortcuts().size() == 1)
            return;
        m_pinned.removeOne(key);
        m_resources.remove(key);
    } else {
        m_pinned.append(key);
        if (!resource.isEmpty())
            m_resources.insert(key, resource);
    }
    saveResources();
    updatePortraits();
    for (int i = 0; i < m_entries.size(); ++i)
        if (m_entries.at(i).key == key)
            emit dataChanged(index(i), index(i), {Pinned});
    save();
}

void SidebarLayoutModel::moveBefore(const QString &key, const QString &before, bool after)
{
    if (isPlugin(key) || isPlugin(before)) {
        for (const auto &value : sections()) {
            const auto items = value.toMap().value("items").toList();
            QStringList order;
            for (const auto &item : items)
                order.append(item.toMap().value("key").toString());
            const int from = order.indexOf(key), to = order.indexOf(before);
            if (from < 0 || to < 0)
                continue;
            order.removeAt(from);
            order.insert(qBound(0, to + (after ? 1 : 0) - (from < to ? 1 : 0), order.size()), key);
            auto retained = m_pluginOrder;
            for (const auto &item : items)
                retained.removeAll(item.toMap().value("key").toString());
            retained.append(order);
            m_pluginOrder = retained;
            save();
            return;
        }
        return;
    }
    int from = -1, to = -1;
    for (int i = 0; i < m_entries.size(); ++i) {
        if (m_entries.at(i).key == key)
            from = i;
        if (m_entries.at(i).key == before)
            to = i;
    }
    if (from < 0 || to < 0 || from == to || m_entries.at(from).group != m_entries.at(to).group)
        return;
    const int insertion = to + (after ? 1 : 0);
    const int destination = insertion > from ? insertion - 1 : insertion;
    if (destination == from)
        return;
    beginMoveRows({}, from, from, {}, insertion);
    m_entries.move(from, destination);
    if (!m_pluginOrder.isEmpty()) {
        m_pluginOrder.removeAll(key);
        int target = m_pluginOrder.indexOf(before);
        if (target < 0)
            target = m_pluginOrder.size();
        m_pluginOrder.insert(qMin(m_pluginOrder.size(), target + (after ? 1 : 0)), key);
    }
    endMoveRows();
    save();
}
void SidebarLayoutModel::moveShortcutBefore(const QString &key, const QString &before, bool after)
{
    endShortcutDrag(false);
    const int from = m_pinned.indexOf(key), to = m_pinned.indexOf(before);
    if (from < 0 || to < 0 || from == to)
        return;
    const int insertion = to + (after ? 1 : 0);
    const int destination = insertion > from ? insertion - 1 : insertion;
    if (from == destination)
        return;
    m_pinned.move(from, destination);
    save();
}
LibraryController *SidebarLayoutModel::libraryController() const
{
    return m_library.data();
}
void SidebarLayoutModel::setLibraryController(LibraryController *controller)
{
    if (m_library == controller)
        return;
    if (m_library)
        disconnect(m_library, nullptr, this, nullptr);
    m_library = controller;
    m_defaultPlaylistEntries = controller ? controller->pinnedLayoutEntries() : QVariantList{};
    if (controller) {
        connect(controller, &LibraryController::changed, this, [this] {
            m_defaultPlaylistEntries =
                m_library ? m_library->pinnedLayoutEntries() : QVariantList{};
            emit changed();
        });
        connect(controller, &QObject::destroyed, this, [this] {
            m_defaultPlaylistEntries.clear();
            emit changed();
        });
    }
    applyPlaylistVisibility();
    emit changed();
}
bool SidebarLayoutModel::playlistAreaVisible() const
{
    return !m_hiddenGroups.contains("playlists-owned") ||
           !m_hiddenGroups.contains("playlists-collected");
}
bool SidebarLayoutModel::menuVisible() const
{
    return !m_hiddenGroups.contains("library") &&
           std::any_of(m_entries.cbegin(), m_entries.cend(),
                       [this](const Entry &entry) { return !m_hidden.contains(entry.key); });
}
void SidebarLayoutModel::applyPlaylistVisibility()
{
    if (!m_library)
        return;
    QSet<quint32> hidden;
    if (m_hidden.contains("playlist:created:default"))
        hidden.insert(1);
    if (m_hidden.contains("playlist:created:liked"))
        hidden.insert(2);
    m_library->setHiddenDefaultKinds(hidden);
}
void SidebarLayoutModel::restoreShortcuts()
{
    endShortcutDrag(false);
    m_pinned = {"home", "explore"};
    m_resources.clear();
    saveResources();
    updatePortraits();
    if (!m_entries.isEmpty())
        emit dataChanged(index(0), index(m_entries.size() - 1), {Pinned});
    save();
}
void SidebarLayoutModel::restoreDefaults()
{
    beginResetModel();
    const QStringList order{"favorites", "cloud", "history"};
    std::sort(m_entries.begin(), m_entries.end(), [&order](const Entry &a, const Entry &b) {
        return order.indexOf(a.key) < order.indexOf(b.key);
    });
    m_hidden.clear();
    m_hiddenGroups.clear();
    m_groupOrder.clear();
    m_pluginOrder.clear();
    m_collapsedGroups.clear();
    endResetModel();
    save();
}
} // namespace EchoMusic
