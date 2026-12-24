#include "AppearanceCatalog.h"
#include "SettingsKeys.h"
#include <algorithm>
#include <QTimer>
#include <QLoggingCategory>
#include <utility>
namespace EchoMusic
{
Q_LOGGING_CATEGORY(appearanceLog, "echo.appearance")
namespace
{
const QList<QPair<QString, QString>> builtinSkins{
    {QStringLiteral("cover"), QString::fromUtf8("封面歌词")},
    {QStringLiteral("portrait"), QString::fromUtf8("写真")},
    {QStringLiteral("lyric"), QString::fromUtf8("简洁歌词")},
    {QStringLiteral("fullCover"), QString::fromUtf8("全屏封面")},
    {QStringLiteral("photoWall"), QString::fromUtf8("照片墙")},
    {QStringLiteral("ktv"), QStringLiteral("KTV")}};
}
AppearanceCatalog::AppearanceCatalog(EchoMusic::SettingsStore &s, QObject *p)
    : QObject(p), m_settings(s),
      m_selectedTheme(s.value(SettingsKeys::Appearance::ExtensionTheme).toString()),
      m_selectedSkin(s.value(SettingsKeys::Appearance::ExtensionSkin, "cover").toString()),
      m_themes(*this, "theme"), m_skins(*this, "skin")
{
}
QList<AppearanceEntry *> AppearanceCatalog::entries(const QString &kind) const
{
    QList<AppearanceEntry *> result;
    for (auto e : m_entries)
        if (e && !e->retired && e->kind == kind)
            result << e;
    std::sort(result.begin(), result.end(), [](auto a, auto b) { return a->key < b->key; });
    return result;
}
AppearanceEntry *AppearanceCatalog::find(const QString &key) const
{
    return m_entries.value(key);
}
AppearanceEntry *AppearanceCatalog::theme() const
{
    auto e = find(m_preview.isEmpty() ? m_selectedTheme : m_preview);
    return e && e->kind == "theme" && e->error.isEmpty() ? e : nullptr;
}
AppearanceEntry *AppearanceCatalog::skin() const
{
    auto e = find(m_selectedSkin);
    return e && e->kind == "skin" && e->error.isEmpty() ? e : nullptr;
}
void AppearanceCatalog::invalidatePresentations()
{
    if (std::exchange(m_invalidationPending, true))
        return;
    QTimer::singleShot(0, this, [this] {
        m_invalidationPending = false;
        cancelPreview();
        emit presentationsInvalidated();
    });
}
AppearanceListModel *AppearanceCatalog::themeGroup(const QString &type)
{
    if (!QStringList{"default", "solid", "dynamic"}.contains(type))
        return nullptr;
    const auto name = "group." + type;
    if (auto *existing = findChild<AppearanceListModel *>(name, Qt::FindDirectChildrenOnly))
        return existing;
    auto *model = new AppearanceListModel(*this, "theme");
    model->setObjectName(name);
    model->setTypeFilter(type);
    return model;
}
void AppearanceCatalog::notify(bool theme, bool structureChanged)
{
    const auto refresh = [structureChanged](AppearanceListModel *model) {
        if (structureChanged)
            model->reload();
        else
            model->updateSelection();
    };
    refresh(&m_themes);
    refresh(&m_skins);
    for (auto *model : findChildren<AppearanceListModel *>(Qt::FindDirectChildrenOnly))
        if (model != &m_themes && model != &m_skins)
            refresh(model);
    emit changed();
    if (theme)
        emit themeChanged();
}
bool AppearanceCatalog::insert(AppearanceEntry *entry)
{
    if (!entry || entry->key.isEmpty() || m_entries.size() >= 512 || m_entries.contains(entry->key))
        return false;
    entry->setParent(this);
    entry->configuration()->publish();
    m_entries.insert(entry->key, entry);
    connect(entry->configuration(), &AppearanceConfiguration::changed, this, [this, entry] {
        if (!entry->retired) {
            emit entry->changed();
            // Configuration does not change immutable catalog metadata. Keep
            // delegates alive while a slider writes, and resolve only the live theme.
            if (theme() == entry)
                emit themeChanged();
        }
    });
    notify(entry->kind == "theme", true);
    return true;
}
void AppearanceCatalog::remove(const QString &token)
{
    for (auto e : m_entries)
        if (e && e->token == token) {
            const bool theme = e->kind == "theme";
            m_entries.remove(e->key);
            e->retired = true;
            e->factory = {};
            e->resolver = {};
            e->configuration()->retire();
            emit e->changed();
            if (!m_shuttingDown && e->kind == "skin" && m_selectedSkin == e->key) {
                m_selectedSkin = "cover";
                m_settings.setValue(SettingsKeys::Appearance::ExtensionSkin, "cover");
            }
            if (m_preview == e->key)
                cancelPreview();
            notify(theme, true);
            if (e->configuration()->busy())
                connect(e->configuration(), &AppearanceConfiguration::drained, e,
                        &QObject::deleteLater);
            else
                e->deleteLater();
            return;
        }
}
void AppearanceCatalog::removeInstallation(const QString &installation)
{
    const auto copy = m_entries.values();
    for (auto e : copy)
        if (e && e->installation == installation)
            remove(e->token);
    if (m_selectedTheme.startsWith(installation + ":"))
        clearTheme();
    if (m_selectedSkin.startsWith(installation + ":"))
        chooseSkin("cover");
}
bool AppearanceCatalog::chooseTheme(const QString &key)
{
    auto e = find(key);
    if (!e || e->kind != "theme")
        return false;
    if (!e->error.isEmpty()) {
        e->error.clear();
        emit e->changed();
    }
    disconnect(m_previewOwnerConnection);
    m_preview.clear();
    m_previewOwner = nullptr;
    ++m_previewRevision;
    m_selectedTheme = key;
    qCInfo(appearanceLog) << "theme_selected key=" << key.left(160);
    m_settings.setValue(SettingsKeys::Appearance::ExtensionTheme, key);
    notify(true);
    return true;
}
bool AppearanceCatalog::previewTheme(const QString &key)
{
    return previewOwnedTheme(key, nullptr);
}
bool AppearanceCatalog::previewOwnedTheme(const QString &key, QObject *owner)
{
    auto e = find(key);
    if (!e || e->kind != "theme" || !e->error.isEmpty())
        return false;
    if (m_preview == key && m_previewOwner == owner)
        return true;
    disconnect(m_previewOwnerConnection);
    const auto revision = ++m_previewRevision;
    m_preview = key;
    m_previewOwner = owner;
    if (owner)
        m_previewOwnerConnection = connect(owner, &QObject::destroyed, this, [this, revision] {
            if (revision == m_previewRevision)
                cancelPreview();
        });
    notify(true);
    return true;
}
void AppearanceCatalog::cancelOwnedPreview(QObject *owner)
{
    if (owner && m_previewOwner == owner)
        cancelPreview();
}
void AppearanceCatalog::cancelPreview()
{
    if (m_preview.isEmpty())
        return;
    disconnect(m_previewOwnerConnection);
    m_preview.clear();
    m_previewOwner = nullptr;
    ++m_previewRevision;
    notify(true);
}
void AppearanceCatalog::clearTheme()
{
    disconnect(m_previewOwnerConnection);
    m_preview.clear();
    m_previewOwner = nullptr;
    ++m_previewRevision;
    m_selectedTheme.clear();
    m_settings.remove(SettingsKeys::Appearance::ExtensionTheme);
    notify(true);
}
bool AppearanceCatalog::isBuiltinSkin(const QString &key)
{
    return std::any_of(builtinSkins.begin(), builtinSkins.end(),
                       [&key](const auto &skin) { return skin.first == key; });
}
bool AppearanceCatalog::chooseSkin(const QString &key)
{
    auto e = find(key);
    if (!isBuiltinSkin(key) && (!e || e->kind != "skin"))
        return false;
    if (e && !e->error.isEmpty()) {
        e->error.clear();
        emit e->changed();
    }
    m_selectedSkin = key;
    qCInfo(appearanceLog) << "skin_selected key=" << key.left(160);
    m_settings.setValue(SettingsKeys::Appearance::ExtensionSkin, key);
    notify(false);
    return true;
}
void AppearanceCatalog::fail(AppearanceEntry *e, const QString &message)
{
    if (!e || e->retired || !e->error.isEmpty())
        return;
    e->error = message;
    if (m_preview == e->key)
        cancelPreview();
    if (e->kind == "skin" && m_selectedSkin == e->key) {
        m_selectedSkin = "cover";
        m_settings.setValue(SettingsKeys::Appearance::ExtensionSkin, "cover");
    }
    emit e->changed();
    notify(e->kind == "theme");
    emit contributionFailed(e->key, message);
}
void AppearanceCatalog::request(const QString &action)
{
    if (QStringList{"themes", "playback", "closePlayback", "skins", "settings", "source",
                    "comments", "barrage", "closeSkinSettings"}
            .contains(action))
        emit requestRaised(action);
}
QVariantMap AppearanceCatalog::resolveTheme(const QVariantMap &input)
{
    auto e = theme();
    if (!e)
        return {};
    auto values = e->schema.recipe(e->configuration()->values());
    if (e->colorMode != "inherit")
        values["colorMode"] = e->colorMode;
    ThemeSettings::merge(
        values, e->definition.value(input.value("dark").toBool() ? "dark" : "light").toMap());
    if (e->resolver) {
        QString error;
        auto state = input;
        state.insert("settings", e->configuration()->values());
        const auto extra = e->resolver(state, error);
        if (!error.isEmpty()) {
            fail(e, error);
            return {};
        }
        ThemeSettings::merge(values, extra);
    }
    return values;
}
AppearanceListModel::AppearanceListModel(AppearanceCatalog &c, QString k)
    : QAbstractListModel(&c), m_catalog(c), m_kind(std::move(k))
{
    m_selectedKey = selectedKey();
}
int AppearanceListModel::rowCount(const QModelIndex &p) const
{
    return p.isValid() ? 0 : filtered().size() + builtinCount();
}
QHash<int, QByteArray> AppearanceListModel::roleNames() const
{
    return {{Qt::UserRole + 1, "entryKey"},    {Qt::UserRole + 2, "title"},
            {Qt::UserRole + 3, "description"}, {Qt::UserRole + 4, "preview"},
            {Qt::UserRole + 5, "selected"},    {Qt::UserRole + 6, "entry"},
            {Qt::UserRole + 7, "variants"},    {Qt::UserRole + 8, "hasSettings"}};
}
QVariant AppearanceListModel::data(const QModelIndex &i, int r) const
{
    const auto all = filtered();
    if (!i.isValid() || i.row() < 0 || i.row() >= all.size() + builtinCount())
        return {};
    if (i.row() < builtinCount()) {
        const auto *theme = m_kind == "theme" ? &ThemeSettings::builtins().at(i.row()) : nullptr;
        switch (r - Qt::UserRole) {
        case 1:
            return m_kind == "theme" ? theme->key : builtinSkins.at(i.row()).first;
        case 2:
            return m_kind == "theme" ? theme->title : builtinSkins.at(i.row()).second;
        case 3:
            return m_kind == "theme" ? theme->description : QString();
        case 4:
            return QUrl();
        case 5:
            return m_kind == "theme" ? selectedKey() == theme->key
                                     : m_catalog.selectedSkin() == builtinSkins.at(i.row()).first;
        case 6:
            return QVariant::fromValue<AppearanceEntry *>(nullptr);
        case 8:
            return true;
        default:
            return {};
        }
    }
    auto e = all[i.row() - builtinCount()];
    switch (r - Qt::UserRole) {
    case 1:
        return e->key;
    case 2:
        return e->title;
    case 3:
        return e->description;
    case 4:
        return e->preview;
    case 5:
        return m_kind == "theme" ? selectedKey() == e->key : m_catalog.selectedSkin() == e->key;
    case 6:
        return QVariant::fromValue(e);
    case 7:
        return e->definition;
    case 8:
        return e->hasSettingsComponent() || !e->schema.sections.isEmpty();
    default:
        return {};
    }
}
QList<AppearanceEntry *> AppearanceListModel::filtered() const
{
    auto result = m_catalog.entries(m_kind);
    if (!m_typeFilter.isEmpty())
        result.removeIf([this](auto *e) { return e->type != m_typeFilter; });
    return result;
}
int AppearanceListModel::builtinCount() const
{
    return m_typeFilter.isEmpty() || m_typeFilter == "default"
               ? (m_kind == "skin" ? int(builtinSkins.size())
                                   : int(ThemeSettings::builtins().size()))
               : 0;
}
void AppearanceListModel::setTypeFilter(const QString &value)
{
    if (m_typeFilter == value || !QStringList{"", "default", "solid", "dynamic"}.contains(value))
        return;
    m_typeFilter = value;
    reload();
    emit typeFilterChanged();
}
void AppearanceListModel::reload()
{
    beginResetModel();
    m_selectedKey = selectedKey();
    endResetModel();
    emit countChanged();
}
QString AppearanceListModel::selectedKey() const
{
    if (m_kind == "skin")
        return m_catalog.selectedSkin();
    // Keep the saved preference while its provider is inactive. The visible
    // selection follows the available theme, independent of temporary previews.
    const auto key = m_catalog.selectedTheme();
    const auto *entry = m_catalog.find(key);
    return entry && entry->kind == "theme" && entry->error.isEmpty() ? key
                                                                     : m_catalog.builtinSelection();
}
void AppearanceListModel::updateSelection()
{
    const auto selected = selectedKey();
    if (m_selectedKey == selected)
        return;
    const auto previous = std::exchange(m_selectedKey, selected);
    const auto entries = filtered();
    const auto builtins = builtinCount();
    // Selection does not replace recipes, previews or catalog identities. Only
    // the former/new selection changes; keep virtual delegates and textures.
    for (int row = 0; row < builtins + entries.size(); ++row) {
        const auto key = row < builtins ? (m_kind == "skin" ? builtinSkins.at(row).first
                                                            : ThemeSettings::builtins().at(row).key)
                                        : entries.at(row - builtins)->key;
        if (key == previous || key == selected)
            emit dataChanged(index(row), index(row), {Qt::UserRole + 5});
    }
}
} // namespace EchoMusic
