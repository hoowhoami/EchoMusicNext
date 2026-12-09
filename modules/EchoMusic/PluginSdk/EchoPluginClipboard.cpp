#include "EchoPluginClipboard.h"
#include "EchoPluginContext.h"
#include "ImageCapture.h"
#include <QFile>
#include <QSemaphore>
#include <QBuffer>
#include <QClipboard>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QImage>
#include <QImageReader>
#include <QTimer>
#include <QtConcurrent>
namespace EchoMusic
{
namespace
{
constexpr qint64 kMaxImageBytes = 8 * 1024 * 1024;
constexpr qint64 kMaxImagePixels = 16 * 1024 * 1024;
constexpr int kMaxImageEdge = 4096;

struct DecodedImage
{
    QImage image;
    QString errorCode;
    QString errorMessage;
};

DecodedImage decodeImage(QIODevice &device)
{
    QImageReader reader(&device);
    reader.setDecideFormatFromContent(true);
    // QImageReader's allocation limit is process-global, so this request relies on
    // its own edge/pixel budget instead of changing state for concurrent decodes.
    // Read the declared size before decoding: a ~200 KiB PNG can still describe
    // an 8000x8000 image that expands to hundreds of MiB.
    const auto size = reader.size();
    if (!size.isValid() || size.width() <= 0 || size.height() <= 0)
        return {{},
                QStringLiteral("InvalidArgument"),
                QStringLiteral("Clipboard image data is not a supported image")};
    if (size.width() > kMaxImageEdge || size.height() > kMaxImageEdge ||
        qint64(size.width()) * size.height() > kMaxImagePixels)
        return {{},
                QStringLiteral("LimitExceeded"),
                QStringLiteral("Clipboard image exceeds 4096 pixels per edge or 16M pixels")};
    const auto image = reader.read();
    if (image.isNull())
        return {{},
                QStringLiteral("InvalidArgument"),
                QStringLiteral("Clipboard image data is not a supported image")};
    // A decoder that ignored the declared header size must not escape the budget.
    if (image.width() > kMaxImageEdge || image.height() > kMaxImageEdge ||
        qint64(image.width()) * image.height() > kMaxImagePixels)
        return {{},
                QStringLiteral("LimitExceeded"),
                QStringLiteral("Clipboard image exceeds 4096 pixels per edge or 16M pixels")};
    return {image, {}, {}};
}
// Admission includes queued work and GUI delivery: canceling an operation must
// not refund its slot while its worker or decoded image is still retained.
QSemaphore imageSlots(2);
struct ImageSlot
{
    ~ImageSlot()
    {
        imageSlots.release();
    }
};
template <typename Decode>
EchoPluginOperation *writeDecodedImage(EchoPluginOperation *op, Decode decode)
{
    if (!imageSlots.tryAcquire()) {
        op->fail("LimitExceeded", "At most two clipboard image writes may be in flight");
        return op;
    }
    const auto slot = std::make_shared<ImageSlot>();
    op->start();
    auto *watcher = new QFutureWatcher<DecodedImage>(op);
    QObject::connect(watcher, &QFutureWatcher<DecodedImage>::finished, op, [op, watcher, slot] {
        const auto decoded = watcher->result();
        watcher->deleteLater();
        if (op->finished())
            return;
        if (!decoded.errorCode.isEmpty()) {
            op->fail(decoded.errorCode, decoded.errorMessage);
            return;
        }
        auto *clipboard = QGuiApplication::clipboard();
        if (!clipboard) {
            op->fail("Unavailable", "System clipboard is unavailable");
            return;
        }
        clipboard->setImage(decoded.image, QClipboard::Clipboard);
        op->succeed();
    });
    watcher->setFuture(QtConcurrent::run([decode = std::move(decode), slot] { return decode(); }));
    return op;
}
} // namespace
EchoPluginClipboard::EchoPluginClipboard(EchoPluginContext &scope) : QObject(&scope), m_scope(scope)
{
}
EchoPluginOperation *EchoPluginClipboard::read()
{
    return m_scope.permissions()->authorize(
        "clipboardRead", tr("读取系统剪贴板文本"), [](auto *op) {
            auto *clipboard = QGuiApplication::clipboard();
            if (!clipboard) {
                op->fail("Unavailable", "System clipboard is unavailable");
                return;
            }
            const auto text = clipboard->text(QClipboard::Clipboard);
            if (text.toUtf8().size() > 1024 * 1024) {
                op->fail("LimitExceeded", "Clipboard text exceeds 1 MiB");
                return;
            }
            op->succeed(text);
        });
}
EchoPluginRegistration *EchoPluginClipboard::onChanged(const QString &id, const QJSValue &callback,
                                                       bool immediate)
{
    auto *clipboard = QGuiApplication::clipboard();
    if (!clipboard || !callback.isCallable() || !m_scope.permissions()->granted("clipboardRead"))
        return nullptr;
    auto *lease = m_scope.registration("clipboard", id);
    if (!lease)
        return nullptr;
    // Disposed handles can remain readable while JS retains them, but the
    // activation must not accumulate every past subscription/registration.
    m_scope.engine().newQObject(lease);
    connect(lease, &EchoPluginRegistration::activeChanged, lease, [lease] {
        if (!lease->active())
            QTimer::singleShot(0, lease, [lease] {
                lease->setParent(nullptr);
                QQmlEngine::setObjectOwnership(lease, QQmlEngine::JavaScriptOwnership);
            });
    });
    const QPointer<EchoPluginRegistration> guard(lease);
    const auto epoch = m_scope.accountEpoch();
    auto *timer = new QTimer(lease);
    timer->setSingleShot(true);
    struct State
    {
        bool dirty = false;
        QPointer<EchoPluginOperation> operation;
    };
    auto state = std::make_shared<State>();
    connect(timer, &QTimer::timeout, lease, [this, guard, timer, callback, epoch, state] {
        if (!guard || !guard->active() || !m_scope.active() || epoch != m_scope.accountEpoch() ||
            !m_scope.permissions()->granted("clipboardRead"))
            return;
        state->dirty = false;
        auto *op = m_scope.invokeRegistered(callback, guard, {});
        state->operation = op;
        const auto finished = [guard, state, timer] {
            state->operation.clear();
            if (guard && guard->active() && state->dirty)
                timer->start(0);
        };
        connect(op, &EchoPluginOperation::completed, guard, finished);
        if (op->finished())
            finished();
    });
    lease->stage(
        [clipboard, guard, timer, state, immediate] {
            if (!guard || !guard->active())
                return false;
            connect(clipboard, &QClipboard::dataChanged, guard, [timer, state] {
                state->dirty = true;
                if (!state->operation)
                    timer->start(0);
            });
            if (immediate)
                timer->start(0);
            return true;
        },
        [clipboard, guard, timer, state] {
            timer->stop();
            timer->deleteLater();
            if (guard)
                disconnect(clipboard, nullptr, guard, nullptr);
            if (state->operation)
                state->operation->cancel();
        });
    connect(&m_scope, &EchoPluginContext::sessionInvalidated, lease,
            &EchoPluginRegistration::dispose);
    connect(m_scope.host().permissions, &PluginPermissionStore::revoked, lease,
            [scope = QPointer<EchoPluginContext>(&m_scope), guard](const QString &installation,
                                                                   const QString &capability) {
                if (scope && guard && installation == scope->installationId() &&
                    capability == "clipboardRead")
                    guard->dispose();
            });
    if (m_scope.committed() && !lease->commit())
        lease->dispose();
    return lease;
}
EchoPluginOperation *EchoPluginClipboard::write(const QString &text)
{
    auto *op = m_scope.operation();
    if (op->finished())
        return op;
    if (text.toUtf8().size() > 1024 * 1024) {
        op->fail("LimitExceeded", "Clipboard text exceeds 1 MiB");
        return op;
    }
    op->start();
    QTimer::singleShot(0, op, [op, text] {
        if (op->finished())
            return;
        auto *clipboard = QGuiApplication::clipboard();
        if (!clipboard) {
            op->fail("Unavailable", "System clipboard is unavailable");
            return;
        }
        clipboard->setText(text, QClipboard::Clipboard);
        op->succeed();
    });
    return op;
}
EchoPluginOperation *EchoPluginClipboard::writeImage(const QByteArray &bytes)
{
    auto *op = m_scope.operation();
    if (op->finished())
        return op;
    if (bytes.isEmpty()) {
        op->fail("InvalidArgument", "Clipboard image data is empty");
        return op;
    }
    if (bytes.size() > kMaxImageBytes) {
        op->fail("LimitExceeded", "Clipboard image exceeds 8 MiB");
        return op;
    }
    return writeDecodedImage(op, [bytes] {
        QBuffer buffer;
        buffer.setData(bytes);
        buffer.open(QIODevice::ReadOnly);
        return decodeImage(buffer);
    });
}
EchoPluginOperation *EchoPluginClipboard::writeImageCapture(ImageCaptureLease *capture)
{
    auto *op = m_scope.operation();
    if (op->finished())
        return op;
    const auto retained = capture ? capture->retainFile() : ImageCaptureLease::RetainedFile{};
    if (!retained.artifact) {
        op->fail("InvalidArgument", "A ready image capture is required");
        return op;
    }
    if (retained.bytes > kMaxImageBytes) {
        op->fail("LimitExceeded", "Clipboard image exceeds 8 MiB");
        return op;
    }
    return writeDecodedImage(op, [retained] {
        QFile file(retained.path);
        if (!file.open(QIODevice::ReadOnly) || file.size() != retained.bytes)
            return DecodedImage{{}, "Unavailable", "Captured image is unavailable"};
        return decodeImage(file);
    });
}
} // namespace EchoMusic
