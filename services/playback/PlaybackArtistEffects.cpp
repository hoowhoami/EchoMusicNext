#include "PlaybackAudioControls.h"
#include "SettingsKeys.h"
#include <QFileInfo>
#include <QJsonObject>
#include <QRegularExpression>
namespace EchoMusic
{
namespace
{
QString artistId(const QVariant &raw)
{
    const auto id = raw.toString().trimmed().toULongLong();
    return id ? QString::number(id) : QString();
}
QString artistName(const QString &name)
{
    return name.simplified().toCaseFolded();
}
} // namespace
bool PlaybackAudioControls::Artist::matches(const Artist &other) const
{
    if (!id.isEmpty() && !other.id.isEmpty())
        return id == other.id;
    return !name.isEmpty() && name == other.name;
}
void PlaybackAudioControls::restoreArtistFiles()
{
    using namespace SettingsKeys::Audio;
    m_artistAutoSwitch = m_settings.value(ArtistEffectAutoSwitch, false).toBool();
    if (m_irsPaths.isEmpty())
        return;
    const QString prefix = DownloadedEffectsPrefix;
    for (const auto &key : m_settings.allKeys()) {
        if (!key.startsWith(prefix + "artist-"))
            continue;
        const auto path = m_settings.value(key).toString();
        if (!m_irsPaths.contains(path))
            continue;
        const auto metadata =
            m_settings.value(ArtistEffectMetadataPrefix + key.mid(prefix.size())).toMap();
        m_artistFiles.insert(path, Artist{artistId(metadata.value("id")),
                                          artistName(metadata.value("name").toString())});
    }
}
bool PlaybackAudioControls::needsArtistMetadata() const
{
    for (const auto &artist : m_artistFiles)
        if (artist.id.isEmpty() && artist.name.isEmpty())
            return true;
    return false;
}
void PlaybackAudioControls::rememberArtistEffect(const QVariantMap &row)
{
    if (row.value("source") != "artist")
        return;
    const auto identity = "artist-" + row.value("id").toString();
    const auto path = downloadedImpulseResponse(identity);
    if (path.isEmpty())
        return;
    const Artist artist{artistId(row.value("artist_id")),
                        artistName(row.value("artist_name").toString())};
    if (artist.id.isEmpty() && artist.name.isEmpty())
        return;
    const auto existing = m_artistFiles.constFind(path);
    if (existing != m_artistFiles.cend() && (!existing->id.isEmpty() || !existing->name.isEmpty()))
        return;
    m_artistFiles.insert(path, artist);
    m_settings.setValue(SettingsKeys::Audio::ArtistEffectMetadataPrefix + identity,
                        QVariantMap{{"id", artist.id}, {"name", artist.name}});
    m_failedArtistFiles.remove(path);
    refreshArtistEffect();
}
void PlaybackAudioControls::setArtistTrack(const QString &name, const QJsonArray &refs)
{
    if (m_trackArtist == name && m_artistRefs == refs)
        return;
    m_trackArtist = name;
    m_artistRefs = refs;
    Artist next;
    bool multiple = false;
    for (const auto &value : refs) {
        const auto ref = value.toObject();
        const Artist current{artistId(ref.value("id").toVariant()),
                             artistName(ref.value("name").toString())};
        if (current.id.isEmpty() && current.name.isEmpty())
            continue;
        if ((!next.id.isEmpty() || !next.name.isEmpty()) && !next.matches(current)) {
            multiple = true;
            break;
        }
        if (!current.id.isEmpty())
            next.id = current.id;
        if (!current.name.isEmpty())
            next.name = current.name;
    }
    const auto fullName = artistName(name);
    if (next.name.isEmpty())
        next.name = fullName;
    // A combined display string can have only the lead singer's ID. A group
    // such as AC/DC can still match its own effect by the whole credit.
    static const QRegularExpression separator(
        QStringLiteral(R"([/、,，&＆;；|+＋]|\s(?:feat|ft)\.?\s)"));
    const bool combinedName = fullName.contains(separator);
    if (multiple && !combinedName)
        next = {}; // Distinct credits cannot be reduced to a lead singer's display name.
    else if (combinedName || next.name.contains(separator)) {
        multiple = true;
        next = {QString(), fullName.isEmpty() ? next.name : fullName};
    }
    if (!m_artist.matches(next) || multiple != m_combinedArtist) {
        m_artistSuppressed = false;
        m_failedArtistFiles.clear();
    }
    m_artist = next;
    m_combinedArtist = multiple;
    refreshArtistEffect();
}
void PlaybackAudioControls::setArtistAutoSwitch(bool enabled)
{
    if (m_artistAutoSwitch == enabled)
        return;
    m_artistAutoSwitch = enabled;
    m_settings.setValue(SettingsKeys::Audio::ArtistEffectAutoSwitch, enabled);
    m_artistSuppressed = false;
    m_failedArtistFiles.clear();
    refreshArtistEffect();
    emit artistAutoSwitchChanged();
    emit changed();
}
void PlaybackAudioControls::manualSelection()
{
    // Changing the processing route can make a previously unsupported artist file
    // eligible. It must not override an explicit preset, original sound or local IR.
    if (m_artistAutoSwitch && (!m_artist.id.isEmpty() || !m_artist.name.isEmpty()))
        m_artistSuppressed = true;
    m_artistOverride.clear();
}
void PlaybackAudioControls::refreshArtistEffect()
{
    const auto candidate = artistCandidate();
    if (candidate == m_artistOverride)
        return;
    m_artistOverride = candidate;
    if (candidate.isEmpty() && m_irsEnabled && !QFileInfo(m_irs).isReadable()) {
        // A missing manual file must not leave the previous singer's graph running.
        // Retain the stored choice in case the file becomes available next launch.
        m_irsEnabled = false;
        emit fileNotice(tr("原音效文件不可读取，已恢复原声"), false);
    }
    applyEffect();
    if (!m_ready)
        emit changed();
}
} // namespace EchoMusic
