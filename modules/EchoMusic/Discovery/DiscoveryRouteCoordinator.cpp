#include "DiscoveryRouteCoordinator.h"
#include "DiscoveryService.h"
#include "RouteController.h"
namespace EchoMusic
{
DiscoveryRouteCoordinator::DiscoveryRouteCoordinator(DiscoveryService &service,
                                                     RouteController &router, bool networkEnabled,
                                                     QObject *parent)
    : QObject(parent)
{
    for (const auto &entry :
         {std::pair{"recommendation-detail", "RecommendationDetailPage"},
          std::pair{"home", "HomePage"}, std::pair{"recommend-songs", "DailyRecommendPage"},
          std::pair{"ranking", "RankingPage"}, std::pair{"new-song", "RecommendationDetailPage"},
          std::pair{"discover-flow", "DiscoverFlowPage"},
          std::pair{"personal-fm", "PersonalFmPage"}}) {
        const auto name = QString::fromLatin1(entry.first);
        RouteController::Definition definition{
            name,
            name == "recommendation-detail" ? "/main/recommendation-detail/:id"
            : name == "home"                ? "/main/home"
            : name == "ranking"             ? "/main/ranking"
            : name == "new-song"            ? "/main/new-song"
            : name == "personal-fm"         ? "/main/personal-fm"
            : name == "discover-flow"       ? "/main/discover-flow"
                                            : "/main/recommend",
            QUrl("qrc:/qt/qml/EchoMusic/Discovery/" + QString::fromLatin1(entry.second) + ".qml"),
            {},
            true,
            true,
            false,
            {{"service", QVariant::fromValue(&service)}}};
        if (name == "ranking" || name == "new-song" || name == "recommend-songs" ||
            name == "recommendation-detail" || name == "discover-flow") {
            definition.loadingComponent =
                QUrl("qrc:/qt/qml/EchoMusic/Discovery/DiscoveryRouteLoading.qml");
            if (name == "ranking")
                definition.loadingProperties = {{"heading", tr("排行榜")}, {"typeLabel", "RANK"}};
            else if (name == "recommend-songs")
                definition.loadingProperties = {{"heading", tr("每日推荐")},
                                                {"typeLabel", "RECOMMEND"}};
            else if (name == "new-song")
                definition.loadingProperties = {
                    {"heading", tr("新歌速递")},
                    {"typeLabel", "RECOMMEND"},
                    {"tabLabels",
                     QStringList{tr("全部"), tr("华语"), tr("欧美"), tr("韩国"), tr("日本")}}};
            else if (name == "discover-flow")
                definition.loadingProperties = {{"heading", tr("概念免费听")},
                                                {"showCover", false},
                                                {"tabLabels", QStringList{}},
                                                {"spinnerContent", true},
                                                {"loadingText", tr("正在获取推荐")}};
        }
        if (name == "home") {
            definition.loadingComponent =
                QUrl("qrc:/qt/qml/EchoMusic/Discovery/RecommendationRouteLoading.qml");
            definition.loadingProperties = {
                {"subtitle", service.greeting() + tr("，发现下一首心动好歌")}};
        } else if (!definition.loadingComponent.isEmpty())
            definition.loadingProperties.insert("pageName", name);
        router.registerPage(std::move(definition));
    }
    connect(&router, &RouteController::pageActivated, this,
            [&service, networkEnabled](RouteContext *context) {
                if (context->name() == "new-song")
                    service.setDetailCard("new");
                if (context->name() == "recommendation-detail")
                    service.setDetailCard(context->query().contains("tag") ? QString{}
                                                                           : context->resourceId());
                service.setPage(context->name(), context->instanceId(), networkEnabled);
            });
    connect(&router, &RouteController::pageRefreshed, this, [&service](RouteContext *context) {
        if (context->name() == "discover-flow") {
            service.loadDiscoverFlow(false);
        } else if (context->name() == "recommendation-detail" || context->name() == "new-song") {
            auto *feed =
                context->query().contains("tag") ? service.recommendationFeed(context) : nullptr;
            auto *card = service.recommendationCard(
                context->name() == "new-song" ? "new" : context->resourceId());
            auto *collection = feed ? feed->collection() : card ? card->collection() : nullptr;
            if (collection) {
                collection->setQuery({});
                collection->clearSort();
                collection->clearSelection();
            }
            if (feed)
                feed->refresh();
            else if (card)
                service.refreshCard(card->key());
        }
    });
}
} // namespace EchoMusic
