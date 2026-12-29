#pragma once
#include <QQuickAsyncImageProvider>
class QNetworkAccessManager;

namespace EchoMusic
{
// One provider per application engine. The injected image client owns all
// network and disk-cache policy, including the encoded response limit.
class BarCoverProvider final : public QQuickAsyncImageProvider
{
public:
    explicit BarCoverProvider(QNetworkAccessManager *client) : m_client(client) {}
    static constexpr auto Name = "echo-bar-cover";
    static constexpr int Side = 800;
    static constexpr int PixelBytes = Side * Side * 4;
    static QUrl source(const QUrl &url);
    QQuickImageResponse *requestImageResponse(const QString &id, const QSize &) override;

private:
    QNetworkAccessManager *const m_client;
};
} // namespace EchoMusic
