pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Controls
import EchoMusic.Playback
import EchoMusic.Theme
import EchoMusic.Shell

SettingsSection {
    id: section
    property real uiScale: 1
    required property PlaybackService playback
    required property WindowController windowService
    readonly property TaskbarLyricController taskbar: windowService.taskbar
    readonly property TaskbarLyricPreferences style: taskbar.settings
    // 未指定字色时的推导值（与任务栏条自身一致）：已播 = 主题强调色，
    // 未播 = 任务栏前景色，随系统深浅色切换。
    readonly property color defaultPlayedInk: Theme.store.lyricAccent(Theme.accent)
    readonly property color defaultUnplayedInk: taskbar.dark ? "#ffffff" : "#000000"
    heading: qsTr("任务栏歌词")
    glyph: "layout-bottombar"
    visible: taskbar.available

    SettingsRow {
        heading: qsTr("启用任务栏歌词")
        description: qsTr("在任务栏空闲区域显示当前歌词，自动避开按钮与托盘")
        EchoSwitch {
            colors: Theme.floating
            checked: section.taskbar.enabled
            enabled: section.taskbar.available
            Accessible.name: qsTr("启用任务栏歌词")
            onToggled: section.taskbar.enabled = checked
        }
    }
    SettingsDivider {}
    SettingsRow {
        heading: qsTr("显示位置")
        description: qsTr("自动模式优先显示在所选一侧，空间不足时换到另一侧；固定模式贴住任务栏边缘；拖拽模式可手动摆放")
        EchoSelect {
            colors: Theme.floating
            implicitWidth: 180
            model: [qsTr("自动靠左"), qsTr("自动靠右"), qsTr("固定靠左"), qsTr("固定靠右"), qsTr("手动拖拽"), qsTr("空闲区居中")]
            // The picker order is TaskbarLyricPreferences::Position's declaration
            // order, so the index is the preference value itself.
            currentIndex: section.style.position
            onActivated: section.style.position = currentIndex
        }
    }
    SettingsDivider {}
    SettingsRow {
        heading: qsTr("播放时显示")
        EchoSelect {
            colors: Theme.floating
            implicitWidth: 180
            model: [qsTr("封面"), qsTr("歌词"), qsTr("封面+歌词")]
            currentIndex: section.style.playingDisplay
            onActivated: section.style.playingDisplay = currentIndex
        }
    }
    SettingsDivider {}
    SettingsRow {
        heading: qsTr("暂停时显示")
        EchoSelect {
            objectName: "taskbarPausedDisplay"
            colors: Theme.floating
            implicitWidth: 180
            model: [qsTr("封面"), qsTr("歌曲"), qsTr("封面+歌曲"), qsTr("封面+歌词")]
            currentIndex: section.style.pausedDisplay
            onActivated: section.style.pausedDisplay = currentIndex
        }
    }
    SettingsDivider {}
    SettingsRow {
        heading: qsTr("最大宽度")
        description: qsTr("超出空闲区域时自动收缩（160 - 800 像素）")
        EchoSpinBox {
            implicitWidth: 130
            // The picker owns the range; the preferences clamp the stored
            // value to the same bounds (see TaskbarLyricPreferences).
            from: 160
            to: 800
            stepSize: 20
            value: section.style.maxWidth
            // Every field commits on leaving the input (EchoSpinBox), so the
            // steppers and typed input both arrive here.
            onValueModified: section.style.maxWidth = Math.round(value)
        }
    }
    SettingsDivider {}
    SettingsRow {
        heading: qsTr("歌曲信息偏移高度")
        description: qsTr("展开时歌曲信息向上避开进度条的高度，0 为垂直居中（0 - %1 逻辑像素）").arg(section.style.infoOffsetMax)
        EchoSpinBox {
            implicitWidth: 130
            // Same split as the width picker above; the ceiling is half the
            // strip's seek area height (TaskbarLyricWindow).
            from: 0
            to: section.style.infoOffsetMax
            stepSize: 1
            value: section.style.infoOffset
            // Same commit path as the width field above.
            onValueModified: section.style.infoOffset = Math.round(value)
        }
    }
    SettingsDivider {}
    FontFamilySettingsRow {
        heading: qsTr("任务栏歌词字体")
        description: qsTr("任务栏歌词条使用的字体，跟随全局或单独指定")
        selectorName: "settingsTaskbarLyricFont"
        family: Theme.store.taskbarLyricFont
        onFamilySelected: selectedFamily => Theme.store.taskbarLyricFont = selectedFamily
    }
    SettingsDivider {}
    SettingsRow {
        heading: qsTr("歌词字号")
        description: section.style.singleLineEffective ? qsTr("单行字号为 11 至 48 像素，实际大小受任务栏高度限制") : qsTr("字号为 11 至 22 像素，高度不足时只显示一行")
        EchoSpinBox {
            implicitWidth: 130
            // Same split as the width picker above.
            from: 11
            to: section.style.fontSizeMax
            stepSize: 1
            value: section.style.fontSize
            // Same commit path as the width field above.
            onValueModified: section.style.fontSize = Math.round(value)
        }
    }
    SettingsDivider {}
    SettingsRow {
        visible: section.style.playingDisplay !== TaskbarLyricPreferences.CoverOnly
        heading: qsTr("单行模式")
        description: qsTr("只显示当前歌词，隐藏翻译、音译和下一句")
        EchoSwitch {
            colors: Theme.floating
            checked: section.style.singleLine
            Accessible.name: qsTr("单行模式")
            onToggled: section.style.singleLine = checked
        }
    }
    SettingsDivider {
        visible: section.style.playingDisplay !== TaskbarLyricPreferences.CoverOnly
    }
    SettingsRow {
        heading: qsTr("显示翻译")
        description: qsTr("歌词带翻译时在任务栏内一并显示")
        EchoSwitch {
            colors: Theme.floating
            enabled: !section.style.singleLineEffective
            checked: !section.style.singleLineEffective && section.style.showTranslation
            Accessible.name: qsTr("显示翻译")
            onToggled: section.style.showTranslation = checked
        }
    }
    SettingsDivider {}
    LyricColorSettingsRow {
        objectName: "taskbarLyricColors"
        uiScale: section.uiScale
        heading: qsTr("文字颜色")
        description: qsTr("分别设置已播与未播字色，也可跟随封面取色")
        customized: section.style.playedColor.length > 0 || section.style.unplayedColor.length > 0 || section.style.followCoverColor || section.style.unplayedFollowCoverColor
        coverColor: section.playback.coverColor
        playedColor: LyricColors.playedText(section.style, Theme.store.lyricAccent(section.playback.coverColor), section.defaultPlayedInk)
        unplayedColor: LyricColors.unplayedText(section.style, Theme.store.lyricAccent(section.playback.coverColor), section.defaultUnplayedInk)
        followsCover: section.style.followCoverColor
        unplayedFollowsCover: section.style.unplayedFollowCoverColor
        onColorChosen: (unplayed, value, follow) => {
            if (unplayed) {
                section.style.unplayedFollowCoverColor = follow;
                if (!follow)
                    section.style.unplayedColor = value;
            } else {
                section.style.followCoverColor = follow;
                if (!follow)
                    section.style.playedColor = value;
            }
        }
        onResetRequested: section.style.resetColors()
    }
    SettingsDivider {}
    SettingsRow {
        heading: qsTr("副行颜色")
        description: qsTr("译文、音译等副行使用的颜色，可单独设置或跟随封面")
        LyricSecondaryColorControl {
            uiScale: section.uiScale
            preferences: section.style
            resolvedColor: LyricColors.secondary(section.style, Theme.store.lyricAccent(section.playback.coverColor), section.taskbar.dark ? "#bcbcbc" : "#666666")
            coverColor: Theme.store.lyricAccent(section.playback.coverColor)
        }
    }
    SettingsDivider {}
    SettingsRow {
        heading: qsTr("逐字进度")
        description: qsTr("逐字歌词按时间着色，普通歌词整行高亮")
        EchoSwitch {
            colors: Theme.floating
            checked: section.style.wordByWord
            Accessible.name: qsTr("逐字进度")
            onToggled: section.style.wordByWord = checked
        }
    }
}
