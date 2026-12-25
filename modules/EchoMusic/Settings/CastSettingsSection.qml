pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Templates as T
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Shell
import EchoMusic.Playback

SettingsSection {
    id: section
    required property ShellSettings settings
    required property WindowController windowService
    required property PlaybackService playback
    property T.Popup surface: null
    readonly property CastService output: playback.cast
    readonly property bool resourceActive: visible && Window.window !== null && Window.window.visible && Window.window.visibility !== Window.Minimized
    heading: qsTr("投放")
    glyph: "cast"
    onResourceActiveChanged: output.setBrowsingFor(section, resourceActive)
    Component.onCompleted: output.setBrowsingFor(section, resourceActive)
    Component.onDestruction: output.setBrowsingFor(section, false)
    SettingsRow {
        heading: qsTr("启用投放")
        description: qsTr("搜索并连接 DLNA、AirPlay 和插件提供的设备")
        EchoSwitch {
            objectName: "settingsCastEnabled"
            checked: section.output.enabled
            colors: Theme.floating
            Accessible.name: qsTr("启用投放")
            onToggled: section.output.enabled = checked
        }
    }
    SettingsDivider {}
    SettingsRow {
        heading: qsTr("当前输出")
        description: section.output.remote && section.output.activeSourceLabel.length ? qsTr("%1 · %2").arg(section.output.activeTitle).arg(section.output.activeSourceLabel) : section.output.activeTitle
        statusText: section.output.errorMessage.length ? section.output.errorMessage : section.output.searching && section.output.deviceCount === 0 ? qsTr("正在搜索投放设备...") : ""
        statusColor: section.output.errorMessage.length ? Theme.floating.dangerText : Theme.floatingSecondaryText
        controlGap: 8
        EchoSoftButton {
            visible: section.output.remote
            text: section.output.busy ? qsTr("停止中") : qsTr("停止投放")
            enabled: !section.output.busy
            colors: Theme.floating
            onClicked: section.output.useLocal()
        }
        EchoSoftButton {
            text: section.output.searching ? qsTr("搜索中") : qsTr("刷新")
            enabled: section.output.enabled && !section.output.busy && !section.output.searching
            colors: Theme.floating
            onClicked: section.output.refresh()
        }
    }
    SettingsDivider {}
    CastDeviceGroup {
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        popupSurface: section.surface
        output: section.output
        maximumListHeight: Math.max(96, Math.min(320, section.Window.height / section.settings.uiScale - 360))
        opacity: section.output.enabled ? 1 : 0.58
    }
    SettingsDivider {}
    SettingsRow {
        heading: qsTr("清除设备记录")
        description: qsTr("清除各设备记住的音量和本机保存的 AirPlay 配对。")
        EchoSoftButton {
            text: qsTr("清除")
            danger: true
            enabled: !section.output.busy
            colors: Theme.floating
            onClicked: section.output.clearRecords()
        }
    }
}
