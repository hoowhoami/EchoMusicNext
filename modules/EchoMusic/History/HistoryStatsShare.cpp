#include "HistoryStatsShare.h"
#include "HistoryService.h"
#include "PlaybackService.h"
#include "SharingCommands.h"
#include <QClipboard>
#include <QLineF>
#include <QDateTime>
#include <QGuiApplication>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickItemGrabResult>
#include <QQuickWindow>
#include <algorithm>
#include <cmath>
#include <utility>
#include <QtMath>

namespace EchoMusic
{
HistoryStatsShare::HistoryStatsShare(HistoryService &history, PlaybackService &playback,
                                     QObject *parent)
    : QObject(parent), m_history(history), m_playback(playback)
{
    QQmlEngine::setObjectOwnership(this, QQmlEngine::CppOwnership);
    m_imageDeadline.setSingleShot(true);
    m_imageDeadline.setInterval(800); // Bound remote artwork without delaying ready images.
    connect(&m_imageDeadline, &QTimer::timeout, this, [this] {
        m_imageExpired = true;
        tryCapture();
    });
    m_clipboardTimer.setSingleShot(true);
    m_clipboardTimer.setInterval(35);
    connect(&m_clipboardTimer, &QTimer::timeout, this, &HistoryStatsShare::tryClipboard);
}
HistoryStatsShare::~HistoryStatsShare()
{
    cancel();
}
void HistoryStatsShare::share(QQuickItem *page, QQuickItem *content)
{
    if (busy() || !page || !content || content->window() != page->window() ||
        content->width() <= 0 || !page->window() || !page->window()->isVisible() ||
        page->window()->visibility() == QWindow::Minimized)
        return;
    auto *context = QQmlEngine::contextForObject(page);
    if (!context)
        return;
    m_window = page->window();
    m_uiScale = QLineF(page->mapToScene(QPointF{}), page->mapToScene(QPointF(1, 0))).length();
    if (m_uiScale <= 0)
        m_uiScale = 1;
    QQmlComponent component(context->engine(),
                            QUrl("qrc:/qt/qml/EchoMusic/History/HistoryStatsCapture.qml"));
    const auto sharer =
        m_playback.sharing() ? m_playback.sharing()->sharerName() : QStringLiteral("EchoMusic");
    auto *stage = qobject_cast<QQuickItem *>(component.createWithInitialProperties(
        {{"stats", m_history.stats()},
         {"viewportWidth", m_window->width() / m_uiScale},
         {"shareTitle", tr("%1 的听歌统计").arg(sharer)},
         {"updatedAt", QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm")}},
        context));
    if (!stage) {
        emit notice(tr("复制听歌统计失败"), true);
        m_window.clear();
        return;
    }
    QQmlEngine::setObjectOwnership(stage, QQmlEngine::CppOwnership);
    stage->setParent(this);
    stage->setParentItem(m_window->contentItem());
    // Preserve the live content's responsive layout, including the sidebar and
    // font/zoom budget. Only the export header and 16px padding are added.
    stage->setWidth(content->width() + 32);
    stage->setX(m_window->width() + 32);
    m_stage = stage;
    m_prepared = false;
    m_imageExpired = false;
    ++m_generation;
    m_connections.append(connect(stage, SIGNAL(pendingImagesChanged()), this, SLOT(tryCapture())));
    m_connections.append(connect(page, &QObject::destroyed, this, &HistoryStatsShare::cancel));
    m_connections.append(connect(m_window, &QWindow::visibilityChanged, this, [this] {
        if (m_window && (!m_window->isVisible() || m_window->visibility() == QWindow::Minimized))
            cancel();
    }));
    // Wait for an actual completed Qt frame so nested layouts are polished.
    // The timer only bounds remote artwork, never corrects layout repeatedly.
    m_connections.append(connect(
        m_window, &QQuickWindow::frameSwapped, this,
        [this] {
            if (!m_stage || m_prepared)
                return;
            m_prepared = true;
            tryCapture();
        },
        Qt::QueuedConnection));
    m_imageDeadline.start();
    emit busyChanged();
    m_window->update();
}
void HistoryStatsShare::tryCapture()
{
    if (!m_stage || !m_window || !m_prepared || m_grab || !m_clipboardImage.isNull() ||
        (!m_imageExpired && m_stage->property("pendingImages").toInt() > 0))
        return;
    m_imageDeadline.stop();
    const auto width = m_stage->width(), height = m_stage->height();
    if (width <= 0 || height <= 0) {
        cancel();
        emit notice(tr("复制听歌统计失败"), true);
        return;
    }
    // Match the source's independent export budget; never shrink to the screen
    // height. Qt applies effective DPR to the requested render target once.
    const qreal ratio = std::min({3., std::max(1., 2048. / height), 8192. / width, 8192. / height,
                                  std::sqrt((16. * 1024 * 1024) / (width * height))});
    const qreal dpr = m_window->effectiveDevicePixelRatio();
    const QSize output(std::max(1, qFloor(width * ratio / dpr)),
                       std::max(1, qFloor(height * ratio / dpr)));
    m_grab = m_stage->grabToImage(output);
    if (!m_grab) {
        cancel();
        emit notice(tr("复制听歌统计失败"), true);
        return;
    }
    const auto generation = m_generation;
    connect(m_grab.data(), &QQuickItemGrabResult::ready, this, [this, generation] {
        if (generation != m_generation || !m_grab || !m_stage)
            return;
        // Normalize once. Qt's implicit sharing avoids PNG/base64 round trips
        // and a second expected full-size bitmap on every readback attempt.
        m_clipboardImage = m_grab->image().convertToFormat(QImage::Format_RGBA8888);
        m_grab.reset();
        m_clipboardAttempts = 0;
        if (m_clipboardImage.isNull()) {
            cancel();
            emit notice(tr("复制听歌统计失败"), true);
        } else {
            tryClipboard();
        }
    });
}
void HistoryStatsShare::tryClipboard()
{
    if (m_clipboardImage.isNull())
        return;
    auto *clipboard = QGuiApplication::clipboard();
    // Read after the native clipboard has had an event-loop turn. A changed
    // format or occupied clipboard must not produce a false success notice.
    if (m_clipboardAttempts > 0 &&
        clipboard->image().convertToFormat(QImage::Format_RGBA8888) == m_clipboardImage) {
        const auto image = m_clipboardImage;
        cancel();
        emit captured(image);
        emit notice(tr("听歌统计已复制"), false);
        return;
    }
    if (m_clipboardAttempts == 4) {
        cancel();
        emit notice(tr("复制听歌统计失败"), true);
        return;
    }
    ++m_clipboardAttempts;
    clipboard->setImage(m_clipboardImage);
    m_clipboardTimer.start();
}
void HistoryStatsShare::cancel()
{
    const bool wasBusy = busy();
    ++m_generation;
    m_imageDeadline.stop();
    m_clipboardTimer.stop();
    m_clipboardImage = {};
    for (const auto &connection : std::exchange(m_connections, {}))
        disconnect(connection);
    m_grab.reset();
    if (m_stage) {
        m_stage->setParentItem(nullptr);
        m_stage->deleteLater();
        m_stage.clear();
    }
    m_window.clear();
    m_prepared = false;
    if (wasBusy)
        emit busyChanged();
}
} // namespace EchoMusic
