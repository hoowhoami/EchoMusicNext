#import <Cocoa/Cocoa.h>
#include <QMenu>

namespace
{
NSMenuItem *findItem(NSMenu *menu, const QString &text)
{
    for (NSMenuItem *item in menu.itemArray) {
        if (QString::fromNSString(item.title) == text)
            return item;
        if (auto *found = findItem(item.submenu, text))
            return found;
    }
    return nil;
}
} // namespace

quintptr macApplicationDelegate()
{
    return reinterpret_cast<quintptr>(NSApp.delegate);
}

bool macTrayHeadingMatches(QMenu *menu, const QString &title, bool visible)
{
    @autoreleasepool {
        NSMenu *native = menu->toNSMenu();
        // AppKit validates enabled state when the native menu opens.
        [native update];
        // Qt omits invisible actions from the native menu on Cocoa.
        for (NSMenuItem *item in native.itemArray) {
            if (item.isHidden || item.isSeparatorItem)
                continue;
            const auto label = QString::fromNSString(item.title);
            return visible ? label == title && !item.isEnabled
                           : label == QStringLiteral("打开主窗口");
        }
        return false;
    }
}

QStringList macDockMenuLabels()
{
    @autoreleasepool {
        NSMenu *menu = [NSApp.delegate applicationDockMenu:NSApp];
        QStringList labels;
        for (NSMenuItem *item in menu.itemArray)
            if (!item.isSeparatorItem)
                labels.append(QString::fromNSString(item.title));
        return labels;
    }
}

bool macDockHeadingMatches(const QString &title)
{
    @autoreleasepool {
        NSMenu *menu = [NSApp.delegate applicationDockMenu:NSApp];
        if (!menu.numberOfItems)
            return false;
        NSMenuItem *heading = [menu itemAtIndex:0];
        return QString::fromNSString(heading.title) == title && !heading.isEnabled;
    }
}

bool dispatchMacDockAction(const QString &text)
{
    id target = nil;
    SEL action = nullptr;
    @autoreleasepool {
        NSMenu *menu = [NSApp.delegate applicationDockMenu:NSApp];
        NSMenuItem *item = findItem(menu, text);
        if (!item || !item.isEnabled)
            return false;
        target = item.target;
        action = item.action;
    }
    // Like the Dock process: the serialized menu has gone away, and sender is nil.
    return [NSApp sendAction:action to:target from:nil];
}

bool dispatchMacMenuAction(QMenu *menu, const QString &text)
{
    NSMenu *native = menu->toNSMenu();
    for (NSInteger index = 0; index < native.numberOfItems; ++index) {
        if (QString::fromNSString([native itemAtIndex:index].title) == text) {
            [native performActionForItemAtIndex:index];
            return true;
        }
    }
    return false;
}
