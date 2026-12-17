#pragma once
#include "PlaybackPreferences.h"
#include "PlaybackRepository.h"
#include <QAbstractListModel>
#include <QPointer>
namespace EchoMusic
{
/// Bounded per-account summaries. Queue snapshots and playable payloads remain in their own stores.
class PlaybackResume final : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(QString kind READ kind WRITE setKind NOTIFY kindChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(quint64 revision READ revision NOTIFY changed)
    Q_PROPERTY(QString target READ target NOTIFY targetChanged)
    Q_PROPERTY(QString targetTrack READ targetTrack NOTIFY targetChanged)
public:
    explicit PlaybackResume(PlaybackPreferences &preferences);
    void attach(PlaybackRepository *repository, quint64 account);
    void switchAccount(quint64 account);
    static qint64 resumePosition(qint64 position, qint64 duration);
    qint64 start(const QString &source, const PlaybackTrack &track);
    void complete(const QString &source, const PlaybackTrack &track);
    void checkpoint(const QString &source, const QString &title, const PlaybackTrack &track,
                    qint64 position, qint64 duration);
    QString kind() const
    {
        return m_kind;
    }
    void setKind(const QString &value);
    int count() const
    {
        return m_visible.size();
    }
    int rowCount(const QModelIndex &parent = {}) const override
    {
        return parent.isValid() ? 0 : count();
    }
    QVariant data(const QModelIndex &, int) const override;
    QHash<int, QByteArray> roleNames() const override
    {
        return {{Qt::UserRole + 1, "record"}};
    }
    quint64 revision() const
    {
        return m_revision;
    }
    QString target() const
    {
        return m_target;
    }
    QString targetTrack() const
    {
        return m_targetTrack;
    }
    Q_INVOKABLE QVariantList cards(const QString &source, const QString &keyword) const;
    Q_INVOKABLE void forget(const QString &key);
    Q_INVOKABLE void locate(const QString &key);
    Q_INVOKABLE bool located(const QString &key);
    Q_INVOKABLE QVariantList playbackCards(const QString &albumId, const QVariantList &artists,
                                           const QString &queue) const;
    Q_INVOKABLE void cancelLocate();
signals:
    void changed();
    void kindChanged();
    void countChanged();
    void recordsLoaded();
    void dismissed();
    void targetChanged();
    void notFound();

private:
    void reload();
    void removeRecord(const QString &key);
    void project();
    PlaybackPreferences &m_preferences;
    QPointer<PlaybackRepository> m_repository;
    QHash<QString, QJsonObject> m_records;
    QStringList m_order, m_visible;
    QString m_kind = "album", m_target, m_targetTrack;
    QSet<QString> m_detached;
    quint64 m_account = 0, m_generation = 0, m_revision = 0, m_ticket = 0;
    bool m_enabled = false;
};
} // namespace EchoMusic
