#pragma once
#include <QQuickAsyncImageProvider>
#include <functional>
#include <utility>
class QNetworkReply;

namespace EchoMusic
{
// One provider per application engine. The injected request function owns all
// network and disk-cache policy, including the encoded response limit.
class BarCoverProvider final : public QQuickAsyncImageProvider
{
public:
    // Called on the requesting thread. The reply belongs to the supplied parent.
    using Fetch = std::function<QNetworkReply *(const QUrl &, QObject *)>;
    explicit BarCoverProvider(Fetch fetch) : m_fetch(std::move(fetch)) {}
    static constexpr auto Name = "echo-bar-cover";
    static constexpr int Side = 800;
    static constexpr int PixelBytes = Side * Side * 4;
    static QUrl source(const QUrl &url);
    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &) override;

private:
    const Fetch m_fetch;
};
} // namespace EchoMusic
