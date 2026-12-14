#include <QQuickWindow>
#import <Cocoa/Cocoa.h>
namespace EchoMusic
{
bool mountMacWallpaper(QQuickWindow *window)
{
    auto *panel = reinterpret_cast<NSView *>(window->winId()).window;
    if (!panel)
        return false;
    panel.ignoresMouseEvents = YES;
    panel.hasShadow = NO;
    panel.hidesOnDeactivate = NO;
    panel.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces |
                               NSWindowCollectionBehaviorStationary |
                               NSWindowCollectionBehaviorIgnoresCycle;
    panel.level = CGWindowLevelForKey(kCGDesktopIconWindowLevelKey) - 1;
    if (window->isVisible())
        [panel orderFrontRegardless];
    return true;
}
} // namespace EchoMusic
