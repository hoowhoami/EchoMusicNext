#import <Cocoa/Cocoa.h>
#include <QQuickWindow>
#include <QRectF>
#include <QScopeGuard>

namespace EchoMusic
{
void setMacDockHidden(bool hidden)
{
    @autoreleasepool {
        [NSApp setActivationPolicy:hidden ? NSApplicationActivationPolicyAccessory
                                          : NSApplicationActivationPolicyRegular];
    }
}
void configureMacWindow(QQuickWindow *window)
{
    // Native getters can return autoreleased windows before AppKit's event
    // loop starts. Keep these borrowed references local to the adapter call.
    @autoreleasepool {
        if (!window)
            return;
        // Qt owns the native window and its standard buttons. Keep their default
        // AppKit layout; suppress the native title and background over custom chrome.
        auto *content = reinterpret_cast<NSView *>(window->winId());
        content.window.titleVisibility = NSWindowTitleHidden;
        // Qt 6.12.1 assigns the raw 0x00800000 flag to AppKit BOOL, which is a
        // signed char on x86_64 and truncates to NO. Normalize explicitly after
        // native creation and Qt's window-state updates, including fullscreen exit.
        content.window.titlebarAppearsTransparent =
            window->flags().testFlag(Qt::NoTitleBarBackgroundHint) ? YES : NO;
        // Expanded titlebar content is still an AppKit drag surface even when
        // Quick accepts its controls. Only the explicit controller move may enable
        // native movement; do not replace Qt's view/class or native button targets.
        content.window.movableByWindowBackground = NO;
        content.window.movable = NO;
    }
}
bool startMacWindowMove(QQuickWindow *window)
{
    @autoreleasepool {
        auto *content = reinterpret_cast<NSView *>(window->winId());
        auto *native = [content.window retain];
        if (!native)
            return false;
        native.movable = YES;
        // The system loop can process closing events. Keep NSWindow alive until
        // Qt's modal drag returns, then revoke permission before the next press.
        const auto restore = qScopeGuard([native] {
            native.movable = NO;
            [native release];
        });
        return window->startSystemMove();
    }
}
QRectF macCaptionBounds(QQuickWindow *window)
{
    @autoreleasepool {
        if (!window || !window->handle())
            return {};
        auto *content = reinterpret_cast<NSView *>(window->winId());
        auto *native = content.window;
        if (!native || (native.styleMask & NSWindowStyleMaskFullScreen))
            return {};
        QRectF bounds;
        const NSWindowButton kinds[]{NSWindowCloseButton, NSWindowMiniaturizeButton,
                                     NSWindowZoomButton};
        for (const auto kind : kinds) {
            auto *button = [native standardWindowButton:kind];
            if (!button.superview)
                return {};
            const auto rect = [button convertRect:button.bounds toView:content];
            const auto top =
                content.isFlipped ? rect.origin.y : content.bounds.size.height - NSMaxY(rect);
            bounds = bounds.united(QRectF(rect.origin.x, top, rect.size.width, rect.size.height));
        }
        // QWindow geometry is in Qt DIP; AppKit coordinates are window points.
        // Application UI zoom is applied later by QML, independently of this scale.
        const auto pointScale =
            window->width() > 0 ? content.bounds.size.width / window->width() : 1.;
        return pointScale > 0 ? QRectF(bounds.topLeft() / pointScale, bounds.size() / pointScale)
                              : QRectF{};
    }
}
} // namespace EchoMusic
