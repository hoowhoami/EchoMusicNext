#include "ListeningRankService.h"
#include "AccountService.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QDate>
#include <QLocale>
#include <utility>
namespace EchoMusic
{
namespace
{
QString number(const QJsonValue &value)
{
    return value.isDouble() ? QLocale().toString(value.toInteger()) : QStringLiteral("—");
}
QString speed(const QJsonValue &value)
{
    return value.isDouble() && value.toDouble() > 0
               ? QLocale().toString(value.toDouble(), 'g', 3) + QStringLiteral("×")
               : QString();
}
} // namespace
ListeningRankService::ListeningRankService(ApiClient &api, AccountService &account, QObject *parent)
    : QObject(parent), m_api(api), m_account(account), m_revision(api.sessionRevision())
{
    for (auto &bucket : m_buckets)
        bucket.model = std::make_unique<ListeningRankModel>(this);
    connect(&api, &ApiClient::succeeded, this, &ListeningRankService::succeeded);
    connect(&api, &ApiClient::failed, this,
            [this](quint64 id, int, const QByteArray &bytes) { failed(id, bytes); });
    const auto reset = [this] {
        clear();
        m_revision = m_api.sessionRevision();
        emit changed();
        QMetaObject::invokeMethod(
            this,
            [this] {
                if (m_active && valid() && !loaded())
                    load(1);
            },
            Qt::QueuedConnection);
    };
    connect(&api, &ApiClient::sessionChanged, this, reset);
    connect(&account, &AccountService::sessionAdopted, this, reset);
}
ListeningRankService::~ListeningRankService()
{
    for (auto &b : m_buckets)
        cancel(b);
}
void ListeningRankService::cancel(Bucket &b)
{
    b.publication.cancel();
    const auto id = std::exchange(b.request, 0);
    if (id)
        m_api.cancel(id);
}
void ListeningRankService::clear()
{
    for (auto &b : m_buckets) {
        cancel(b);
        b.model->replace({});
        b.summary = {};
        b.error.clear();
        b.publication.reset();
        b.loaded = false;
        b.page = b.requestedPage = 1;
        b.lastCount = 0;
        b.age.invalidate();
    }
    m_growth = {};
    m_category = 0;
}
bool ListeningRankService::valid() const
{
    return m_revision == m_api.sessionRevision() && m_account.userId() &&
           m_account.userId() == m_api.currentAccountUserId();
}
void ListeningRankService::activate()
{
    m_active = true;
    if (!loaded() || !current().age.isValid() || current().age.elapsed() >= 30000)
        load(1);
}
void ListeningRankService::deactivate()
{
    m_active = false;
    for (auto &b : m_buckets)
        cancel(b);
    emit changed();
}
void ListeningRankService::selectCategory(int index)
{
    if (index < 0 || index >= int(m_buckets.size()) || index == m_category)
        return;
    cancel(m_buckets[m_category]);
    m_category = index;
    emit changed();
    if (m_active && !loaded())
        load(1);
}
void ListeningRankService::refresh()
{
    load(1);
}
void ListeningRankService::nextPage()
{
    if (hasNext())
        load(page() + 1);
}
void ListeningRankService::previousPage()
{
    if (page() > 1)
        load(page() - 1);
}
void ListeningRankService::retry()
{
    load(current().requestedPage);
}
void ListeningRankService::load(int page)
{
    if (!m_active || !valid() || loading() || page < 1)
        return;
    auto &b = m_buckets[m_category];
    b.requestedPage = page;
    b.token =
        b.publication.begin(m_api.sessionRevision(), QString::number(m_category), b.loaded).token;
    b.error.clear();
    b.request =
        m_api.listeningRank(ApiClient::ListeningRankScope(m_category + 2), quint32(page), 30);
    if (!b.request)
        b.error = tr("听歌榜单加载失败，请重试");
    emit changed();
}
void ListeningRankService::succeeded(quint64 id, const QByteArray &bytes)
{
    if (!id || !valid())
        return;
    for (auto &b : m_buckets)
        if (b.request == id) {
            b.request = 0;
            auto result = QJsonDocument::fromJson(bytes).object();
            const auto entries = result.take("entries").toArray();
            b.summary = result;
            b.loaded = true;
            b.page = b.requestedPage;
            b.lastCount = entries.size();
            b.error.clear();
            b.age.start();
            m_growth = result;
            b.publication.publishValue(b.token, true, {}, [&] { b.model->replace(entries); });
            emit changed();
            return;
        }
}
void ListeningRankService::failed(quint64 id, const QByteArray &bytes)
{
    if (!id || !valid())
        return;
    for (auto &b : m_buckets)
        if (b.request == id) {
            b.request = 0;
            b.error = ApiClient::errorMessage(bytes, tr("听歌榜单加载失败"));
            emit changed();
            return;
        }
}
QStringList ListeningRankService::labels() const
{
    const auto province = m_growth.value("province_name").toString(),
               city = m_growth.value("city_name").toString();
    return {tr("全球年榜"), province.isEmpty() ? tr("省月榜") : province + tr("月榜"),
            city.isEmpty() ? tr("市周榜") : city + tr("周榜")};
}
bool ListeningRankService::hasNext() const
{
    if (!loaded() || !current().lastCount)
        return false;
    const auto total = current().summary.value("total");
    return total.isDouble() ? qint64(page()) * 30 < total.toInteger() : current().lastCount == 30;
}
QString ListeningRankService::ownRank() const
{
    const auto rank = current().summary.value("rank"),
               percent = current().summary.value("rank_percent");
    if (rank.isDouble() && rank.toInteger() > 0)
        return tr("第 %1 名").arg(number(rank));
    if (percent.isDouble())
        return tr("TOP %1%").arg(QLocale().toString(percent.toDouble(), 'g', 5));
    return QStringLiteral("—");
}
QString ListeningRankService::ownPoints() const
{
    return number(current().summary.value("period_points"));
}
QVariantMap ListeningRankService::growth() const
{
    const auto grade = m_growth.value("grade"), next = m_growth.value("next_grade");
    const auto points = m_growth.value("current_points"), start = m_growth.value("grade_points"),
               target = m_growth.value("next_grade_points");
    const bool known = points.isDouble() && start.isDouble() && target.isDouble() &&
                       target.toDouble() > start.toDouble();
    const auto remaining = m_growth.value("remaining_minutes"),
               minutes = m_growth.value("listening_minutes");
    const auto registered =
        QDate::fromString(m_growth.value("registered_at").toString().left(10), "yyyy-MM-dd");
    const auto today = QDate::currentDate();
    QString age = QStringLiteral("—");
    if (registered.isValid() && registered <= today) {
        int months = (today.year() - registered.year()) * 12 + today.month() - registered.month();
        if (registered.addMonths(months) > today)
            --months;
        age = tr("%1 年 %2 个月").arg(months / 12).arg(months % 12);
    }
    QStringList tiers;
    const auto speeds = m_growth.value("speed_tiers").toObject();
    for (const auto &value : speeds) {
        const auto text = speed(value);
        if (!text.isEmpty())
            tiers.append(text);
    }
    return {{"known", grade.isDouble()},
            {"level", grade.isDouble() ? "Lv." + number(grade) : QStringLiteral("—")},
            {"progressKnown", known},
            {"progress", known ? qBound(0.,
                                        (points.toDouble() - start.toDouble()) /
                                            (target.toDouble() - start.toDouble()),
                                        1.)
                               : 0.},
            {"points", number(points) + " / " + number(target)},
            {"remaining", remaining.isDouble() && next.isDouble()
                              ? tr("再听 %1 分钟升至 Lv.%2").arg(number(remaining), number(next))
                              : QString()},
            {"duration", minutes.isDouble() ? tr("%1 小时").arg(QLocale().toString(
                                                  minutes.toDouble() / 60., 'f', 0))
                                            : QStringLiteral("—")},
            {"age", age},
            {"boosted", m_growth.value("listening_speed").toDouble() > 1},
            {"speed", speed(m_growth.value("listening_speed"))},
            {"tiers", tiers.join(" / ")}};
}
} // namespace EchoMusic
