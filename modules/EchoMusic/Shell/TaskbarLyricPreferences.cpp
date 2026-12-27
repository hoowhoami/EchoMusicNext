#include <QColor>
#include "SettingsKeys.h"
#include "TaskbarLyricPreferences.h"
namespace EchoMusic
{
namespace
{
/// The stored vocabulary of the position modes. One table, so the settings
/// file, the parser and the writer can never drift apart.
struct PositionKey
{
    TaskbarLyricPreferences::Position value;
    QLatin1StringView key;
};

constexpr PositionKey kPositionKeys[] = {
    {TaskbarLyricPreferences::Position::AutoLeft, QLatin1StringView("left")},
    {TaskbarLyricPreferences::Position::AutoRight, QLatin1StringView("right")},
    {TaskbarLyricPreferences::Position::FixedLeft, QLatin1StringView("fixedLeft")},
    {TaskbarLyricPreferences::Position::FixedRight, QLatin1StringView("fixedRight")},
    {TaskbarLyricPreferences::Position::Center, QLatin1StringView("center")},
    {TaskbarLyricPreferences::Position::Drag, QLatin1StringView("drag")},
};

/// Parses a stored key. "auto" is what older builds wrote and anything unknown
/// can come from a hand-edited file; both land on the shipped default.
TaskbarLyricPreferences::Position positionFromKey(QStringView key)
{
    for (const auto &entry : kPositionKeys) {
        if (key == entry.key)
            return entry.value;
    }
    return TaskbarLyricPreferences::Position::AutoRight;
}

/// Empty stays empty (meaning "derived default"); a real colour is stored in the
/// same #rrggbb form the picker produces. A null QString means "not a colour",
/// so the caller keeps its previous state (an empty QString is valid input).
QString normalizedInk(const QString &value)
{
    if (value.isEmpty())
        return QStringLiteral("");
    if (!QColor(value).isValid())
        return QString();
    return QColor(value).name(QColor::HexRgb);
}
} // namespace

void TaskbarLyricPreferences::setPlayingDisplay(int value)
{
    if (value < CoverOnly || value > CoverAndText || m_playingDisplay == value)
        return;
    m_playingDisplay = value;
    m_settings.setValue(SettingsKeys::Taskbar::Prefix + SettingsKeys::TaskbarFields::PlayingDisplay,
                        value);
    emit changed();
}
void TaskbarLyricPreferences::setPausedDisplay(int value)
{
    if (value < CoverOnly || value > CoverAndLyrics || m_pausedDisplay == value)
        return;
    m_pausedDisplay = value;
    m_settings.setValue(SettingsKeys::Taskbar::Prefix + SettingsKeys::TaskbarFields::PausedDisplay,
                        value);
    emit changed();
}
QString TaskbarLyricPreferences::positionKey(Position value)
{
    for (const auto &entry : kPositionKeys) {
        if (entry.value == value)
            return QString::fromLatin1(entry.key);
    }
    return QString::fromLatin1(kPositionKeys[1].key);
}

TaskbarLyricPreferences::TaskbarLyricPreferences(EchoMusic::SettingsStore &settings,
                                                 QObject *parent)
    : QObject(parent), m_settings(settings)
{
    setSecondaryColor(
        settings
            .value(SettingsKeys::Taskbar::Prefix + SettingsKeys::TaskbarFields::SecondaryColor,
                   QString())
            .toString());
    setSecondaryFollowCoverColor(
        settings
            .value(SettingsKeys::Taskbar::Prefix +
                       SettingsKeys::TaskbarFields::SecondaryFollowCoverColor,
                   false)
            .toBool());
    setPlayedColor(
        settings
            .value(SettingsKeys::Taskbar::Prefix + SettingsKeys::TaskbarFields::PlayedColor,
                   QString())
            .toString());
    setUnplayedColor(
        settings
            .value(SettingsKeys::Taskbar::Prefix + SettingsKeys::TaskbarFields::UnplayedColor,
                   QString())
            .toString());
    setFollowCoverColor(
        settings
            .value(SettingsKeys::Taskbar::Prefix + SettingsKeys::TaskbarFields::FollowCoverColor,
                   false)
            .toBool());
    setUnplayedFollowCoverColor(
        settings
            .value(SettingsKeys::Taskbar::Prefix +
                       SettingsKeys::TaskbarFields::UnplayedFollowCoverColor,
                   false)
            .toBool());
    m_playingDisplay = qBound<int>(
        CoverOnly,
        settings
            .value(SettingsKeys::Taskbar::Prefix + SettingsKeys::TaskbarFields::PlayingDisplay,
                   int(CoverAndText))
            .toInt(),
        CoverAndText);
    m_pausedDisplay = qBound<int>(
        CoverOnly,
        settings
            .value(SettingsKeys::Taskbar::Prefix + SettingsKeys::TaskbarFields::PausedDisplay,
                   int(CoverAndText))
            .toInt(),
        CoverAndLyrics);
    m_position = positionFromKey(
        settings.value(SettingsKeys::Taskbar::Prefix + SettingsKeys::TaskbarFields::Position)
            .toString());
    setMaxWidth(settings
                    .value(SettingsKeys::Taskbar::Prefix + SettingsKeys::TaskbarFields::MaxWidth,
                           m_maxWidth)
                    .toInt());
    setInfoOffset(
        settings
            .value(SettingsKeys::Taskbar::Prefix + SettingsKeys::TaskbarFields::InfoOffset,
                   m_infoOffset)
            .toInt());
    m_singleLine =
        settings
            .value(SettingsKeys::Taskbar::Prefix + SettingsKeys::TaskbarFields::SingleLine, false)
            .toBool();
    setFontSize(settings
                    .value(SettingsKeys::Taskbar::Prefix + SettingsKeys::TaskbarFields::FontSize,
                           m_fontSize)
                    .toInt());
    setShowTranslation(
        settings
            .value(SettingsKeys::Taskbar::Prefix + SettingsKeys::TaskbarFields::ShowTranslation,
                   m_showTranslation)
            .toBool());
    setWordByWord(
        settings
            .value(SettingsKeys::Taskbar::Prefix + SettingsKeys::TaskbarFields::WordByWord,
                   m_wordByWord)
            .toBool());
    setDragOffsetX(
        settings
            .value(SettingsKeys::Taskbar::Prefix + SettingsKeys::TaskbarFields::DragOffsetX,
                   m_dragOffsetX)
            .toInt());
}

void TaskbarLyricPreferences::setPosition(Position value)
{
    if (m_position == value)
        return;
    m_position = value;
    m_settings.setValue(SettingsKeys::Taskbar::Prefix + SettingsKeys::TaskbarFields::Position,
                        positionKey(value));
    emit changed();
}

void TaskbarLyricPreferences::setMaxWidth(int value)
{
    // The range mirrors the settings spin box (160 - 800) and the reference
    // EchoMusic shared/taskbar.ts clamp. The QML side owns the picker range;
    // this clamp is the storage-side guard for values written by an older
    // build or a hand-edited settings file.
    value = qBound(160, value, 800);
    if (m_maxWidth == value)
        return;
    m_maxWidth = value;
    m_settings.setValue(SettingsKeys::Taskbar::Prefix + SettingsKeys::TaskbarFields::MaxWidth,
                        value);
    emit changed();
}

void TaskbarLyricPreferences::setInfoOffset(int value)
{
    // 0 keeps the song info vertically centered; the ceiling is InfoOffsetMax,
    // half the seek area's height (TaskbarLyricWindow's TaskbarLyricSeekBar,
    // 12 DIP) - the shift the strip shipped with before this preference
    // existed. The QML picker reads the same bound from infoOffsetMax; see
    // setMaxWidth for the split of responsibilities between the picker and the
    // storage guard.
    value = qBound(0, value, InfoOffsetMax);
    if (m_infoOffset == value)
        return;
    m_infoOffset = value;
    m_settings.setValue(SettingsKeys::Taskbar::Prefix + SettingsKeys::TaskbarFields::InfoOffset,
                        value);
    emit changed();
}

void TaskbarLyricPreferences::setSingleLine(bool value)
{
    if (m_singleLine == value)
        return;
    m_singleLine = value;
    m_settings.setValue(SettingsKeys::Taskbar::Prefix + SettingsKeys::TaskbarFields::SingleLine,
                        value);
    emit changed();
}

void TaskbarLyricPreferences::setFontSize(int value)
{
    // Only the effective size is capped by the mode. Keep the preferred size
    // across cover-only and two-line display changes, including a restart.
    value = qBound(11, value, 48);
    if (m_fontSize == value)
        return;
    m_fontSize = value;
    m_settings.setValue(SettingsKeys::Taskbar::Prefix + SettingsKeys::TaskbarFields::FontSize,
                        value);
    emit changed();
}

void TaskbarLyricPreferences::setShowTranslation(bool value)
{
    if (m_showTranslation == value)
        return;
    m_showTranslation = value;
    m_settings.setValue(
        SettingsKeys::Taskbar::Prefix + SettingsKeys::TaskbarFields::ShowTranslation, value);
    emit changed();
}

void TaskbarLyricPreferences::setWordByWord(bool value)
{
    if (m_wordByWord == value)
        return;
    m_wordByWord = value;
    m_settings.setValue(SettingsKeys::Taskbar::Prefix + SettingsKeys::TaskbarFields::WordByWord,
                        value);
    emit changed();
}

void TaskbarLyricPreferences::setDragOffsetX(int value)
{
    if (m_dragOffsetX == value)
        return;
    m_dragOffsetX = qMax(0, value);
    m_settings.setValue(SettingsKeys::Taskbar::Prefix + SettingsKeys::TaskbarFields::DragOffsetX,
                        m_dragOffsetX);
    emit changed();
}

void TaskbarLyricPreferences::setSecondaryColor(const QString &value)
{
    if ((!value.isEmpty() && !QColor(value).isValid()) || m_secondaryColor == value)
        return;
    m_secondaryColor = value;
    m_settings.setValue(SettingsKeys::Taskbar::Prefix + SettingsKeys::TaskbarFields::SecondaryColor,
                        value);
    emit changed();
}
void TaskbarLyricPreferences::setSecondaryFollowCoverColor(bool value)
{
    if (m_secondaryFollowCoverColor == value)
        return;
    m_secondaryFollowCoverColor = value;
    m_settings.setValue(SettingsKeys::Taskbar::Prefix +
                            SettingsKeys::TaskbarFields::SecondaryFollowCoverColor,
                        value);
    emit changed();
}

void TaskbarLyricPreferences::setPlayedColor(const QString &value)
{
    const QString normalized = normalizedInk(value);
    if (normalized.isNull() || m_playedColor == normalized)
        return;
    m_playedColor = normalized;
    m_settings.setValue(SettingsKeys::Taskbar::Prefix + SettingsKeys::TaskbarFields::PlayedColor,
                        normalized);
    emit changed();
}

void TaskbarLyricPreferences::setUnplayedColor(const QString &value)
{
    const QString normalized = normalizedInk(value);
    if (normalized.isNull() || m_unplayedColor == normalized)
        return;
    m_unplayedColor = normalized;
    m_settings.setValue(SettingsKeys::Taskbar::Prefix + SettingsKeys::TaskbarFields::UnplayedColor,
                        normalized);
    emit changed();
}

void TaskbarLyricPreferences::setFollowCoverColor(bool value)
{
    if (m_followCoverColor == value)
        return;
    m_followCoverColor = value;
    m_settings.setValue(
        SettingsKeys::Taskbar::Prefix + SettingsKeys::TaskbarFields::FollowCoverColor, value);
    emit changed();
}

void TaskbarLyricPreferences::setUnplayedFollowCoverColor(bool value)
{
    if (m_unplayedFollowCoverColor == value)
        return;
    m_unplayedFollowCoverColor = value;
    m_settings.setValue(SettingsKeys::Taskbar::Prefix +
                            SettingsKeys::TaskbarFields::UnplayedFollowCoverColor,
                        value);
    emit changed();
}

void TaskbarLyricPreferences::resetColors()
{
    // Only the 文字颜色 row's own pair: the 副行颜色 row has its own reset and
    // must keep whatever the user picked there.
    setPlayedColor(QString());
    setUnplayedColor(QString());
    setFollowCoverColor(false);
    setUnplayedFollowCoverColor(false);
}
} // namespace EchoMusic
