#pragma once
#include "ValueCache.h"
#include "FavoriteClassificationCache.h"
#include <QAbstractListModel>
#include <QThreadPool>
#include <QDeadlineTimer>
#include <QJsonObject>
#include <QPointer>
#include <QQmlEngine>
#include <QVariantList>
#include <variant>

namespace EchoMusic
{
class ApiClient;
class FavoriteSongIndex;

/// First visiting the songs tab starts an account-scoped classification job.
/// Only visible covers and card selections belong to the dialog.
class FavoriteClassifications final : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Owned by FavoritesService")
    Q_PROPERTY(int selectedRow READ selectedRow NOTIFY selectionChanged)
    Q_PROPERTY(QString selectedName READ selectedName NOTIFY selectionChanged)
    Q_PROPERTY(QString selectedKey READ selectedKey NOTIFY selectionChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(bool organizing READ organizing NOTIFY changed)
    Q_PROPERTY(QString pendingKey READ pendingKey NOTIFY changed)
    Q_PROPERTY(QString failedKey READ failedKey NOTIFY changed)
    Q_PROPERTY(QString cardError READ cardError NOTIFY changed)
    Q_PROPERTY(int processedCount READ processedCount NOTIFY changed)
    Q_PROPERTY(int totalCount READ totalCount NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
public:
    FavoriteClassifications(ApiClient &, FavoriteSongIndex &, QObject *parent);
    int rowCount(const QModelIndex &parent = {}) const override
    {
        return parent.isValid() ? 0 : m_rows.size();
    }
    QHash<int, QByteArray> roleNames() const override
    {
        return {{Qt::DisplayRole, "classificationRow"}};
    }
    QVariant data(const QModelIndex &index, int role) const override
    {
        return role == Qt::DisplayRole && index.isValid() ? m_rows.value(index.row()) : QVariant{};
    }
    const QVariantList &rows() const
    {
        return m_rows;
    }
    int selectedRow() const
    {
        return m_selectedRow;
    }
    QString selectedName() const
    {
        return m_selected.name;
    }
    QString selectedKey() const
    {
        return m_selected.key;
    }
    bool loading() const
    {
        return organizing() || m_cardRequest;
    }
    bool organizing() const
    {
        return m_request || m_waiting || m_working;
    }
    QString pendingKey() const
    {
        return m_cardRequest ? m_cardKey : QString{};
    }
    QString failedKey() const
    {
        return m_cardError.isEmpty() ? QString{} : m_cardKey;
    }
    QString cardError() const
    {
        return m_cardError;
    }
    int totalCount() const
    {
        return m_positions.size();
    }
    int processedCount() const
    {
        // In-flight and queued IDs have not finished their lookup yet.
        const auto pending = m_request && m_stage == Stage::Facts ? m_batch.size() : 0;
        return totalCount() - m_missing.size() - pending;
    }
    QString error() const
    {
        return m_error;
    }
    void start();
    void clearSelection();
    Q_INVOKABLE void open();
    Q_INVOKABLE void close();
    Q_INVOKABLE void choose(const QString &key);
    Q_INVOKABLE void retry();
    Q_INVOKABLE void requestCover(qint64 id);
    Q_INVOKABLE QString cover(qint64 id) const
    {
        return m_covers.value(id);
    }
    void enableCache(const QString &directory);
    void reset();
    QList<qsizetype> selectedIndices() const;
signals:
    void changed();
    void selectionContentsChanged();
    void selectionChanged();
    void applied();
    void resetRequested();
    void coverChanged(qint64 id);

private:
    friend class FavoritesServiceTestAccess;
    struct Card
    {
        QString key, name;
        int type = 0;
        qint64 version = 0, count = 0, first = 0;
        QList<qint64> ids;
        int row = -1;
        bool local = false;
    };
    enum class Stage
    {
        Definitions,
        Facts
    };
    struct Tags
    {
        bool published = false;
        QList<QPair<QString, QString>> artists;
        QList<int> types;
    };
    // The worker replaces raw cache entries with their track-intrinsic
    // matches. Collection dates and group thresholds belong to the snapshot.
    using Fact = std::variant<QJsonObject, Tags>;
    static Tags match(const QJsonObject &facts);
    struct Result
    {
        QHash<QString, Card> cards;
        QVariantList rows;
        QString selectedKey;
        QList<qint64> selectedIds;
        QHash<qint64, Tags> matched;
    };
    static Result classify(const QJsonArray &source, const QJsonObject &definition,
                           const QHash<qint64, Fact> &facts, const QString &selectedKey);
    void begin();
    void prepare();
    void loadDefinitions();
    void save(quint64 scope, QList<FavoriteClassificationCache::Entry> entries);
    void showServerCards();
    void publish(Result result);
    void updateRows(const QVariantList &rows);
    void nextBatch();
    void rebuild();
    void accept(quint64, const QByteArray &);
    void fail(quint64, const QByteArray &);
    void cancelDialogWork();
    void cancel();
    void acceptSongs(const QJsonObject &result);
    void apply(Card);
    void pumpCovers();
    ApiClient &m_api;
    FavoriteSongIndex &m_source;
    QThreadPool m_worker;
    QString m_cachePath;
    bool m_started = false, m_open = false, m_waiting = false, m_working = false;
    bool m_snapshotChanged = false;
    quint64 m_session = 0, m_request = 0, m_cardRequest = 0;
    Stage m_stage = Stage::Definitions;
    QString m_error, m_cardKey, m_cardError;
    QDeadlineTimer m_sync;
    QJsonObject m_definition;
    ValueCache<qint64, Fact> m_cache{12000, 8 * 1024 * 1024};
    ValueCache<QString, QList<qint64>> m_server{32, 2 * 1024 * 1024};
    QHash<qint64, Fact> m_facts;
    QList<qint64> m_missing, m_batch;
    QHash<qint64, int> m_attempts;
    QHash<qint64, qsizetype> m_positions;
    QHash<QString, Card> m_cards;
    Card m_selected;
    QVariantList m_rows;
    QPointer<QObject> m_consumer, m_coverConsumer;
    QHash<qint64, QString> m_covers;
    QHash<quint64, qint64> m_coverRequests;
    QList<qint64> m_coverQueue;
    int m_reading = 0, m_selectedRow = -1;
};
} // namespace EchoMusic
