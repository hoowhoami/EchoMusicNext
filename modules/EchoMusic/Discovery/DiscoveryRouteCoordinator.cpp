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
          std::pair{"ranking", "RankingPage"}, std::pair{"free-listen", "FreeListenPage"},
          std::pair{"discover-flow", "DiscoverFlowPage"},
          std::pair{"personal-fm", "PersonalFmPage"}}) {
        const auto name = QString::fromLatin1(entry.first);
        RouteController::Definition definition{
            name,
            name == "recommendation-detail" ? "/main/recommendation-detail/:id"
            : name == "home"                ? "/main/home"
            : name == "ranking"             ? "/main/ranking"
            : name == "free-listen"         ? "/main/free-listen"
            : name == "personal-fm"         ? "/main/personal-fm"
            : name == "discover-flow"       ? "/main/discover-flow"
                                            : "/main/recommend",
            QUrl("qrc:/qt/qml/EchoMusic/Discovery/" + QString::fromLatin1(entry.second) + ".qml"),
            {},
            true,
            true,
            false,
            {{"service", QVariant::fromValue(&service)}}};
        if (name == "ranking" || name == "free-listen" || name == "recommend-songs" ||
            name == "recommendation-detail" || name == "discover-flow") {
            definition.loadingComponent =
                QUrl("qrc:/qt/qml/EchoMusic/Discovery/DiscoveryRouteLoading.qml");
            if (name == "ranking")
                definition.loadingProperties = {{"heading", tr("排行榜")}, {"typeLabel", "RANK"}};
            else if (name == "recommend-songs")
                definition.loadingProperties = {{"heading", tr("每日推荐")},
                                                {"typeLabel", "RECOMMEND"}};
            else if (name == "free-listen")
                definition.loadingProperties = {{"heading", tr("免费听")}, {"typeLabel", "FREE"}};
            else if (name == "discover-flow")
                definition.loadingProperties = {{"heading", tr("刷歌")},
                                                {"showCover", false},
                                                {"tabLabels", QStringList{}},
                                                {"spinnerContent", true},
                                                {"loadingText", tr("正在获取推荐")}};
        }
        if (!definition.loadingComponent.isEmpty())
            definition.loadingProperties.insert("pageName", name);
        router.registerPage(std::move(definition));
    }
    connect(&router, &RouteController::pageActivated, this,
            [&service, networkEnabled](RouteContext *context) {
                if (context->name() == "recommendation-detail")
                    service.setDetailCard(context->resourceId() == "3107" ||
                                                  context->query().contains("tag")
                                              ? QString{}
                                              : context->resourceId());
                service.setPage(context->name(), context->instanceId(), networkEnabled);
            });
    connect(&router, &RouteController::pageRefreshed, this, [&service](RouteContext *context) {
        if (context->name() == "discover-flow") {
            service.loadDiscoverFlow(false);
        } else if (context->name() == "recommendation-detail") {
            auto *feed = context->resourceId() == "3107" || context->query().contains("tag")
                             ? service.recommendationFeed(context)
                             : nullptr;
            auto *card = service.recommendationCard(context->resourceId());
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
