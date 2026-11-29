#include "ListeningRankModel.h"
#include <QJsonObject>
#include <QLocale>
namespace EchoMusic
{
QVariant ListeningRankModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= count() || role != Qt::UserRole + 1)
        return {};
    return m_rows.at(index.row());
}
void ListeningRankModel::replace(const QJsonArray &rows)
{
    QVariantList result;
    for (const auto &value : rows) {
        const auto row = value.toObject();
        const auto rank = row.value("rank");
        const auto speed = row.value("listening_speed");
        const auto points = row.value("points");
        result.append(QVariantMap{
            {"rank", rank.isDouble() ? QString::number(rank.toInteger()) : QStringLiteral("—")},
            {"nickname", row.value("nickname").toString().isEmpty()
                             ? tr("未提供昵称")
                             : row.value("nickname").toString()},
            {"avatarUrl", row.value("avatar_url").toString()},
            {"speed", speed.isDouble() ? tr("%1×").arg(QLocale().toString(speed.toDouble(), 'g', 3))
                                       : QString()},
            {"points",
             points.isDouble() ? QLocale().toString(points.toInteger()) : QStringLiteral("—")}});
    }
    beginResetModel();
    m_rows = std::move(result);
    endResetModel();
    emit changed();
}
} // namespace EchoMusic
