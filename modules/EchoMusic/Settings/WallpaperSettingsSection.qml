pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Shell

SettingsSection {
    id: section
    required property WallpaperController controller
    readonly property var options: controller.options
    heading: qsTr("动态歌词壁纸")
    glyph: "photo"
    SettingsRow {
        heading: qsTr("启用动态歌词壁纸")
        description: section.controller.error || qsTr("将歌词显示在桌面背景上，可与桌面歌词同时使用")
        EchoSwitch {
            objectName: "enableWallpaper"
            colors: Theme.floating
            enabled: section.controller.available
            checked: section.controller.enabled
            Accessible.name: section.heading
            onToggled: section.controller.enabled = checked
        }
    }
    Repeater {
        model: section.controller.enabled ? Application.screens : []
        delegate: SettingsRow {
            id: output
            required property var modelData
            required property int index
            readonly property string key: section.controller.displayKey(modelData.name, modelData.serialNumber || "", modelData.manufacturer, modelData.model)
            readonly property var config: section.controller.displays[key] || ({})
            readonly property real refreshRate: section.controller.refreshRates[key] ?? 0
            heading: modelData.name || qsTr("显示器 %1").arg(index + 1)
            description: qsTr("壁纸帧率")
            EchoSelect {
                colors: Theme.floating
                implicitWidth: 130
                objectName: "wallpaperFps"
                Accessible.name: output.heading + " " + output.description
                enabled: output.config.enabled !== false
                options: section.controller.frameRates(output.refreshRate).map(rate => ({
                            label: rate ? qsTr("%1 FPS").arg(rate) : qsTr("不限制"),
                            value: rate
                        }))
                value: section.controller.effectiveFps(output.config.fps ?? 60, output.refreshRate)
                onValueEdited: nextValue => section.controller.configureDisplay(output.key, true, nextValue)
            }
            EchoSwitch {
                colors: Theme.floating
                checked: output.config.enabled !== false
                Accessible.name: output.heading
                onToggled: section.controller.configureDisplay(output.key, checked, output.config.fps ?? 60)
            }
        }
    }
    Repeater {
        model: section.controller.enabled ? [
            {
                title: qsTr("显示内容"),
                key: "follow",
                items: [qsTr("仅歌词"), qsTr("跟随播放页")]
            },
            {
                title: qsTr("暂停时"),
                key: "hidePaused",
                items: [qsTr("暂停壁纸"), qsTr("隐藏壁纸")]
            },
            {
                title: qsTr("配色"),
                key: "palette",
                items: [qsTr("月白"), qsTr("暖杏"), qsTr("天蓝"), qsTr("薄荷")]
            },
            {
                title: qsTr("桌面背景"),
                key: "opaque",
                items: [qsTr("透出系统壁纸"), qsTr("使用封面色")]
            }
        ] : []
        delegate: SettingsRow {
            id: choice
            required property var modelData
            heading: modelData.title
            visible: !section.options.follow || modelData.key === "follow" || modelData.key === "hidePaused"
            EchoSelect {
                colors: Theme.floating
                implicitWidth: 180
                model: choice.modelData.items
                currentIndex: section.options[choice.modelData.key]
                onActivated: i => section.controller.setOption(choice.modelData.key, i)
            }
        }
    }
    Repeater {
        model: section.controller.enabled ? [
            {
                key: "dim",
                label: qsTr("背景压暗（%）"),
                max: 90
            },
            {
                key: "dust",
                label: qsTr("浮尘数量"),
                max: 100
            }
        ] : []
        delegate: SettingsRow {
            id: amount
            required property var modelData
            heading: modelData.label
            visible: !section.options.follow
            EchoSpinBox {
                implicitWidth: 130
                from: 0
                to: amount.modelData.max
                stepSize: 5
                value: section.options[amount.modelData.key]
                onValueModified: section.controller.setOption(amount.modelData.key, Math.round(value))
            }
        }
    }
}
