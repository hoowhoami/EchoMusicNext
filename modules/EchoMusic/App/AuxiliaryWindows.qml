pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Shell
import EchoMusic.Playback

// Non-window owner: each enabled surface owns its own native window and
// remains independent of the replaceable main window and its QML context.
Item {
    id: owner
    required property WindowController windowService
    required property ShellSettings shellSettings
    required property ShellController shellController
    required property PlaybackService playbackService
    property StartupController startup: null
    readonly property bool ready: startup === null || startup.entered
    Binding {
        target: owner.windowService.floating
        property: "miniScale"
        value: owner.shellSettings.uiScale
    }
    // A static sourceComponent resolves the entire window's dependencies
    // when the owner loads. Resolve the local URL only on demand and supply
    // the required properties again on every new instance.
    component WindowLoader: Loader {
        required property bool requested
        required property url windowSource
        required property var initialProperties
        property bool initialized: false
        readonly property bool needed: initialized && requested
        Component.onCompleted: initialized = true
        onNeededChanged: {
            if (needed)
                setSource(windowSource, initialProperties);
            else
                source = "";
        }
    }
    Repeater {
        model: owner.ready && owner.windowService.wallpaper.enabled ? Application.screens : []
        delegate: WindowLoader {
            id: display
            required property var modelData
            readonly property WallpaperController controller: owner.windowService.wallpaper
            readonly property string key: controller.displayKey(modelData.name, modelData.serialNumber || "", modelData.manufacturer, modelData.model)
            readonly property var config: controller.displays[key] || ({})
            requested: config.enabled !== false && (owner.playbackService.playing || !controller.options.hidePaused)
            windowSource: "qrc:/qt/qml/EchoMusic/Shell/LyricWallpaper.qml"
            initialProperties: ({
                    controller: display.controller,
                    surfaceKey: Qt.binding(() => "wallpaper:" + display.key),
                    playback: owner.playbackService,
                    screen: Qt.binding(() => display.modelData),
                    fps: Qt.binding(() => display.controller.effectiveFps(display.config.fps ?? 60, display.controller.refreshRates[display.key] ?? 0))
                })
        }
    }
    WindowLoader {
        requested: owner.ready && owner.windowService.floating.desktopEnabled
        windowSource: "qrc:/qt/qml/EchoMusic/Shell/DesktopLyricWindow.qml"
        initialProperties: ({
                service: owner.windowService.floating,
                playback: owner.playbackService
            })
    }
    WindowLoader {
        requested: owner.ready && owner.windowService.floating.unlockAvailable
        windowSource: "qrc:/qt/qml/EchoMusic/Shell/DesktopLyricUnlockWindow.qml"
        initialProperties: ({
                service: owner.windowService.floating
            })
    }
    WindowLoader {
        requested: owner.ready && owner.windowService.floating.miniActive
        windowSource: "qrc:/qt/qml/EchoMusic/Shell/MiniPlayerWindow.qml"
        initialProperties: ({
                pluginSurfaces: owner.shellController.pluginSurfaces,
                service: owner.windowService.floating,
                playback: owner.playbackService
            })
    }
    WindowLoader {
        requested: owner.ready && owner.windowService.taskbar.enabled
        windowSource: "qrc:/qt/qml/EchoMusic/Shell/TaskbarLyricWindow.qml"
        initialProperties: ({
                controller: owner.windowService.taskbar,
                playback: owner.playbackService
            })
    }
}
