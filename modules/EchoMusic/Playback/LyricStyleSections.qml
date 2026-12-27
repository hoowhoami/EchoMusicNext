pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Theme
import EchoMusic.Controls
import EchoMusic.Playback

ColumnLayout {
    id: settings
    required property LyricAppearance appearance
    required property LyricSkinStyle textStyle
    readonly property bool simpleMode: textStyle === appearance.simple || ktvMode
    readonly property bool ktvMode: textStyle === appearance.ktv
    readonly property bool portraitMode: textStyle === appearance.portrait
    required property color coverColor
    required property real uiScale
    readonly property color resolvedPlayedColor: ktvMode ? LyricColors.ktvPlayed(appearance, coverColor) : LyricColors.skinPlayed(appearance, textStyle, coverColor)
    readonly property color resolvedUnplayedColor: ktvMode ? LyricColors.ktvUnplayed(appearance, coverColor) : LyricColors.skinUnplayed(appearance, textStyle, coverColor)
    Layout.fillWidth: true
    spacing: 18
    // The bounded settings form uses native stacking and shared controls.
    LyricSkinSection {
        heading: qsTr("歌词显示")
        LyricSkinRangeRow {
            visible: !settings.ktvMode
            objectName: "lyricAlignSetting"
            heading: qsTr("歌词位置")
            hint: qsTr("当前歌词在页面高度上的停留位置")
            valueLabel: value === .5 ? qsTr("垂直居中") : Math.round(value * 100) + "%"
            from: 0
            to: 1
            stepSize: .05
            value: settings.textStyle.alignPosition
            onMoved: value => settings.textStyle.alignPosition = value
        }
        LyricSkinToggleRow {
            visible: !settings.ktvMode
            heading: qsTr("隐藏已播放")
            hint: qsTr("只显示当前与后续歌词")
            checked: settings.textStyle.hidePassedLines
            onToggled: value => settings.textStyle.hidePassedLines = value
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
                    resolvedColor: LyricColors.pageSecondary(settings.appearance, settings.textStyle, settings.coverColor, settings.ktvMode ? "#f0ffffff" : Theme.withAlpha(settings.resolvedPlayedColor, .3))
                    coverColor: settings.coverColor
                    uiScale: settings.uiScale
                }
            }
        }
        LyricSkinColorRow {
            heading: qsTr("已播字色")
            hint: qsTr("歌曲已播放部分与逐字高亮")
            actionObjectName: settings.portraitMode ? "portraitPlayedColorAction" : settings.simpleMode ? "simpleLyricSkinColorAction" : "lyricSkinColorAction"
            resetObjectName: settings.portraitMode ? "resetPortraitPlayedColor" : settings.simpleMode ? "simpleResetLyricSkinPlayedColor" : "resetLyricSkinPlayedColor"
            swatchColor: settings.resolvedPlayedColor
            onResetColor: {
                settings.textStyle.useCoverColor = false;
                settings.textStyle.textColor = settings.ktvMode ? "#345bff" : LyricColors.defaultCoverPlayedColor.toString();
            }
            onOpenPicker: playedColorPicker.open()
        }
        LyricSkinColorRow {
            heading: qsTr("未播字色")
            hint: qsTr("未播放歌词的颜色")
            actionObjectName: settings.portraitMode ? "portraitUnplayedColorAction" : settings.simpleMode ? "simpleLyricSkinUnplayedColorAction" : "lyricSkinUnplayedColorAction"
            resetObjectName: settings.portraitMode ? "resetPortraitUnplayedColor" : settings.simpleMode ? "simpleResetLyricSkinUnplayedColor" : "resetLyricSkinUnplayedColor"
            swatchColor: settings.resolvedUnplayedColor
            onResetColor: {
                settings.textStyle.unplayedUseCoverColor = false;
                settings.textStyle.unplayedTextColor = settings.ktvMode ? "#ffffff" : LyricColors.defaultCoverUnplayedColor.toString();
            }
            onOpenPicker: unplayedColorPicker.open()
        }
    }
    LyricSkinSection {
        heading: qsTr("歌词样式")
        LyricTypographyRows {
            preferences: settings.textStyle
        }
    }
    LyricSkinSection {
        heading: qsTr("歌词动画")
        LyricSkinToggleRow {
            objectName: "lyricHighRefreshSetting"
            heading: qsTr("高刷新率动画")
            hint: qsTr("跟随屏幕刷新率，可能增加性能开销；关闭时上限 60fps")
            checked: settings.textStyle.highRefreshRate
            onToggled: value => settings.textStyle.highRefreshRate = value
        }
        LyricSkinToggleRow {
            objectName: "lyricSpringSetting"
            visible: !settings.ktvMode
            heading: qsTr("弹簧动画")
            hint: qsTr("使用物理弹簧驱动歌词位移")
            checked: settings.textStyle.enableSpring
            onToggled: value => settings.textStyle.enableSpring = value
        }
        LyricSkinToggleRow {
            objectName: "lyricBlurSetting"
            visible: !settings.ktvMode
            heading: qsTr("模糊律动")
            hint: qsTr("歌词切换时柔和过渡")
            checked: settings.textStyle.enableBlur
            onToggled: value => settings.textStyle.enableBlur = value
        }
        LyricSkinToggleRow {
            objectName: "lyricScaleSetting"
            visible: !settings.ktvMode
            heading: qsTr("缩放律动")
            hint: qsTr("突出当前播放的歌词行")
            checked: settings.textStyle.enableScale
            onToggled: value => settings.textStyle.enableScale = value
        }
        LyricSkinRangeRow {
            objectName: "lyricFadeSetting"
            heading: qsTr("渐变宽度")
            hint: qsTr("逐字高亮的过渡范围，以字号为单位")
            valueLabel: value.toFixed(2)
            from: .05
            to: 1
            stepSize: .05
            value: settings.textStyle.wordFadeWidth
            onMoved: value => settings.textStyle.wordFadeWidth = value
        }
    }
    EchoPopupLoader {
        id: playedColorPicker
        objectName: "lyricSkinColorPickerOwner"
        hostItem: settings
        sourceComponent: Component {
            EchoColorPickerDialog {
                id: colorPicker
                objectName: settings.portraitMode ? "portraitPlayedColorPicker" : settings.simpleMode ? "simpleLyricSkinColorPicker" : "lyricSkinColorPicker"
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
                objectName: settings.portraitMode ? "portraitUnplayedColorPicker" : settings.simpleMode ? "simpleLyricSkinUnplayedColorPicker" : "lyricSkinUnplayedColorPicker"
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
    LyricSkinSection {
        heading: qsTr("自动收起")
        LyricSkinToggleRow {
            objectName: "lyricAutoCollapseSetting"
            heading: settings.portraitMode ? qsTr("歌词自动收起") : qsTr("自动收起控制栏")
            hint: settings.portraitMode ? qsTr("无操作后保留当前句与翻译、音译") : qsTr("无操作时隐藏底部控制栏，移动鼠标即可恢复")
            checked: settings.textStyle.autoCollapse
            onToggled: value => settings.textStyle.autoCollapse = value
        }
        LyricSkinRangeRow {
            visible: settings.textStyle.autoCollapse
            heading: qsTr("收起延迟")
            valueLabel: value + qsTr(" 秒")
            value: settings.textStyle.collapseDelay
            from: 5
            to: 60
            stepSize: 1
            onMoved: value => settings.textStyle.collapseDelay = value
        }
        LyricSkinToggleRow {
            visible: settings.portraitMode && settings.textStyle.autoCollapse
            heading: qsTr("收起时隐藏控制栏")
            hint: qsTr("移动鼠标恢复操作")
            checked: settings.appearance.portrait.hideControls
            onToggled: value => settings.appearance.portrait.hideControls = value
        }
    }
    function closePopups(): void {
        playedColorPicker.close();
        unplayedColorPicker.close();
    }
}
