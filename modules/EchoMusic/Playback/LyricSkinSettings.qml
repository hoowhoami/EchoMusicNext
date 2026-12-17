pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Theme
import EchoMusic.Controls
import EchoMusic.Playback

ColumnLayout {
    id: settings
    required property LyricAppearance appearance
    property bool simpleMode: false
    property bool fullCover: false
    readonly property var textStyle: simpleMode ? appearance.simple : appearance
    property color coverColor: "#0071e3"
    readonly property color resolvedPlayedColor: simpleMode ? LyricColors.simplePlayed(appearance, coverColor) : LyricColors.played(appearance, coverColor)
    readonly property color resolvedUnplayedColor: simpleMode ? LyricColors.simpleUnplayed(appearance, coverColor) : LyricColors.unplayed(appearance, coverColor)
    property real uiScale: 1
    spacing: 18
    // The bounded settings form uses native stacking and shared controls.
    LyricSkinSection {
        heading: qsTr("歌词显示")
        LyricSkinRangeRow {
            visible: !settings.simpleMode
            objectName: "lyricAlignSetting"
            heading: qsTr("歌词位置")
            hint: qsTr("当前歌词在页面高度上的停留位置")
            valueLabel: value === .5 ? qsTr("垂直居中") : Math.round(value * 100) + "%"
            from: 0
            to: 1
            stepSize: .05
            value: settings.appearance.alignPosition
            onMoved: value => settings.appearance.alignPosition = value
        }
        LyricSkinToggleRow {
            visible: !settings.simpleMode
            heading: qsTr("隐藏已播放")
            hint: qsTr("只显示当前与后续歌词")
            checked: settings.appearance.hidePassedLines
            onToggled: value => settings.appearance.hidePassedLines = value
        }
        LyricSkinSettingRow {
            heading: qsTr("副行颜色")
            hint: qsTr("译文、音译等副行；默认沿用全局设置")
            action: Component {
                LyricSecondaryColorControl {
                    preferences: settings.textStyle
                    resetColor: Qt.rgba(1, 1, 1, .3).toString()
                    colorProperty: "secondaryTextColor"
                    followProperty: "secondaryUseCoverColor"
                    resolvedColor: LyricColors.pageSecondary(settings.appearance, settings.textStyle, settings.coverColor, Theme.withAlpha(settings.resolvedPlayedColor, .3))
                    coverColor: settings.coverColor
                    uiScale: settings.uiScale
                }
            }
        }
        LyricSkinColorRow {
            heading: qsTr("已播字色")
            hint: qsTr("歌曲已播放部分与逐字高亮")
            actionObjectName: settings.simpleMode ? "simpleLyricSkinColorAction" : "lyricSkinColorAction"
            resetObjectName: settings.simpleMode ? "simpleResetLyricSkinPlayedColor" : "resetLyricSkinPlayedColor"
            swatchColor: settings.resolvedPlayedColor
            onResetColor: {
                settings.textStyle.useCoverColor = false;
                settings.textStyle.textColor = LyricColors.defaultCoverPlayedColor.toString();
            }
            onOpenPicker: playedColorPicker.open()
        }
        LyricSkinColorRow {
            heading: qsTr("未播字色")
            hint: qsTr("未播放歌词的颜色，默认为半透明白色")
            actionObjectName: settings.simpleMode ? "simpleLyricSkinUnplayedColorAction" : "lyricSkinUnplayedColorAction"
            resetObjectName: settings.simpleMode ? "simpleResetLyricSkinUnplayedColor" : "resetLyricSkinUnplayedColor"
            swatchColor: settings.resolvedUnplayedColor
            onResetColor: {
                settings.textStyle.unplayedUseCoverColor = false;
                settings.textStyle.unplayedTextColor = LyricColors.defaultCoverUnplayedColor.toString();
            }
            onOpenPicker: unplayedColorPicker.open()
        }
    }
    LyricSkinSection {
        heading: qsTr("歌词样式")
        LyricSkinRangeRow {
            heading: qsTr("字号")
            valueLabel: Math.round(value * 100) + "%"
            from: .7
            to: 1.4
            stepSize: .1
            value: settings.textStyle.fontScale
            onMoved: value => settings.textStyle.fontScale = value
        }
        LyricSkinRangeRow {
            heading: qsTr("字重")
            valueLabel: "W" + value
            from: 100
            to: 900
            stepSize: 100
            value: settings.textStyle.fontWeight
            onMoved: value => settings.textStyle.fontWeight = value
        }
    }
    LyricSkinSection {
        visible: !settings.simpleMode
        heading: qsTr("歌词动画")
        LyricSkinToggleRow {
            heading: qsTr("高刷新率动画")
            hint: qsTr("跟随屏幕刷新率，可能增加性能开销；关闭时上限 60fps")
            checked: settings.appearance.highRefreshRate
            onToggled: value => settings.appearance.highRefreshRate = value
        }
        LyricSkinToggleRow {
            heading: qsTr("弹簧动画")
            hint: qsTr("使用物理弹簧驱动歌词位移")
            checked: settings.appearance.enableSpring
            onToggled: value => settings.appearance.enableSpring = value
        }
        LyricSkinToggleRow {
            heading: qsTr("模糊律动")
            hint: qsTr("歌词切换时柔和过渡")
            checked: settings.appearance.enableBlur
            onToggled: value => settings.appearance.enableBlur = value
        }
        LyricSkinToggleRow {
            heading: qsTr("缩放律动")
            hint: qsTr("突出当前播放的歌词行")
            checked: settings.appearance.enableScale
            onToggled: value => settings.appearance.enableScale = value
        }
        LyricSkinRangeRow {
            heading: qsTr("渐变宽度")
            hint: qsTr("逐字高亮的过渡范围，以字号为单位")
            valueLabel: value.toFixed(2)
            from: .05
            to: 1
            stepSize: .05
            value: settings.appearance.wordFadeWidth
            onMoved: value => settings.appearance.wordFadeWidth = value
        }
    }
    LyricSkinSection {
        visible: !settings.simpleMode
        heading: qsTr("封面显示")
        LyricSkinToggleRow {
            objectName: settings.fullCover ? "fullCoverDynamic" : "dynamicAlbumCover"
            heading: qsTr("动态专辑封面")
            hint: settings.fullCover ? qsTr("视频与静态封面使用相同裁切，无视频时显示静态封面") : qsTr("播放视频封面，无动态资源时使用静态封面")
            checked: settings.fullCover ? settings.appearance.fullCoverDynamic : settings.appearance.dynamicAlbumCover
            onToggled: value => {
                if (settings.fullCover)
                    settings.appearance.fullCoverDynamic = value;
                else
                    settings.appearance.dynamicAlbumCover = value;
            }
        }
        LyricSkinToggleRow {
            visible: settings.fullCover
            objectName: "fullCoverAutoTrim"
            heading: qsTr("自动裁切留白")
            hint: qsTr("裁去上下对称的留白或四周的纯色细边")
            checked: settings.appearance.fullCoverAutoTrim
            onToggled: value => settings.appearance.fullCoverAutoTrim = value
        }
        LyricSkinToggleRow {
            visible: settings.fullCover
            objectName: "fullCoverOpaque"
            heading: qsTr("临时关闭透明与毛玻璃")
            hint: qsTr("仅在全屏封面播放页使用不透明背景，退出后恢复")
            checked: settings.appearance.fullCoverOpaque
            onToggled: value => settings.appearance.fullCoverOpaque = value
        }
    }
    RowLayout {
        spacing: 0
        Layout.fillWidth: true
        Layout.fillHeight: false
        Item {
            Layout.fillWidth: true
        }
        EchoSoftButton {
            objectName: settings.simpleMode ? "simpleResetLyricSkin" : "resetLyricSkin"
            text: qsTr("恢复全部默认")
            colors: Theme.floating
            enabled: settings.fullCover ? settings.appearance.fullCoverCustomized : settings.textStyle.customized
            onClicked: {
                if (settings.fullCover)
                    settings.appearance.resetFullCover();
                else
                    settings.textStyle.resetSkin();
            }
        }
    }
    EchoPopupLoader {
        id: playedColorPicker
        objectName: "lyricSkinColorPickerOwner"
        hostItem: settings
        sourceComponent: Component {
            EchoColorPickerDialog {
                id: colorPicker
                objectName: settings.simpleMode ? "simpleLyricSkinColorPicker" : "lyricSkinColorPicker"
                title: qsTr("选择已播字色")
                uiScale: settings.uiScale
                value: LyricColors.opaqueHex(settings.resolvedPlayedColor)
                dynamicLabel: qsTr("封面主题色")
                dynamicColor: settings.coverColor
                dynamicSelected: settings.textStyle.useCoverColor
                presets: ["#ffffff", "#31cfa1", "#0071e3", "#ffcc00", "#ff6b6b", "#ec4899", "#8b5cf6", "#3b82f6", "#14b8a6", "#f97316", "#a3e635", "#94a3b8"]
                onDynamicConfirmed: {
                    settings.textStyle.textColor = "";
                    settings.textStyle.useCoverColor = true;
                    close();
                }
                onConfirmed: color => {
                    settings.textStyle.useCoverColor = false;
                    settings.textStyle.textColor = color;
                    close();
                }
            }
        }
    }
    EchoPopupLoader {
        id: unplayedColorPicker
        objectName: "lyricSkinUnplayedColorPickerOwner"
        hostItem: settings
        sourceComponent: Component {
            EchoColorPickerDialog {
                id: colorPicker
                objectName: settings.simpleMode ? "simpleLyricSkinUnplayedColorPicker" : "lyricSkinUnplayedColorPicker"
                title: qsTr("选择未播字色")
                uiScale: settings.uiScale
                value: LyricColors.opaqueHex(settings.resolvedUnplayedColor)
                dynamicLabel: qsTr("封面主题色")
                dynamicColor: settings.coverColor
                dynamicSelected: settings.textStyle.unplayedUseCoverColor
                presets: ["#ffffff", "#b9b9b9", "#31cfa1", "#0071e3", "#ffcc00", "#ff6b6b", "#ec4899", "#8b5cf6", "#3b82f6", "#14b8a6", "#f97316", "#94a3b8"]
                onDynamicConfirmed: {
                    settings.textStyle.unplayedTextColor = "";
                    settings.textStyle.unplayedUseCoverColor = true;
                    close();
                }
                onConfirmed: color => {
                    settings.textStyle.unplayedUseCoverColor = false;
                    settings.textStyle.unplayedTextColor = color;
                    close();
                }
            }
        }
    }
    function closePopups(): void {
        playedColorPicker.close();
        unplayedColorPicker.close();
    }
}
