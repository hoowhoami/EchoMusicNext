pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Playback

SettingsSection {
    id: section
    property real uiScale: 1
    required property PlaybackService playback
    heading: qsTr("播放页")
    glyph: "play"
    readonly property color lyricAccent: Theme.store.lyricAccent(section.playback.coverColor)
    FontFamilySettingsRow {
        heading: qsTr("播放页歌词字体")
        description: qsTr("播放页歌词使用的字体，跟随全局或单独指定")
        selectorName: "settingsLyricFont"
        family: Theme.store.lyricFont
        onFamilySelected: selectedFamily => Theme.store.lyricFont = selectedFamily
    }
    SettingsDivider {}
    LyricColorSettingsRow {
        uiScale: section.uiScale
        heading: qsTr("全局歌词颜色")
        description: qsTr("默认歌词颜色；皮肤中单独设置的颜色优先")
        coverColor: section.playback.coverColor
        playedColor: LyricColors.globalPlayed(section.playback.lyricAppearance, section.lyricAccent)
        unplayedColor: LyricColors.globalUnplayed(section.playback.lyricAppearance, section.lyricAccent)
        followsCover: section.playback.lyricAppearance.followCoverColor
        unplayedFollowsCover: section.playback.lyricAppearance.unplayedFollowCoverColor
        customized: section.playback.lyricAppearance.playedColor.length > 0 || section.playback.lyricAppearance.unplayedColor.length > 0 || followsCover || unplayedFollowsCover
        onColorChosen: (unplayed, value, follow) => {
            if (unplayed) {
                section.playback.lyricAppearance.unplayedFollowCoverColor = follow;
                section.playback.lyricAppearance.unplayedColor = follow ? "" : value;
            } else {
                section.playback.lyricAppearance.followCoverColor = follow;
                section.playback.lyricAppearance.playedColor = follow ? "" : value;
            }
        }
        onResetRequested: section.playback.lyricAppearance.resetColors()
    }
    SettingsDivider {}
    SettingsRow {
        heading: qsTr("副行颜色")
        description: qsTr("译文、音译等副行使用的颜色，可单独设置或跟随封面")
        LyricSecondaryColorControl {
            uiScale: section.uiScale
            preferences: section.playback.lyricAppearance
            resolvedColor: LyricColors.secondary(section.playback.lyricAppearance, section.lyricAccent, Theme.withAlpha(LyricColors.globalPlayed(section.playback.lyricAppearance, section.lyricAccent), .3))
            coverColor: section.lyricAccent
        }
    }
    SettingsDivider {}
    readonly property LyricAppearance appearance: playback.lyricAppearance
    SettingsRow {
        heading: qsTr("背景样式")
        description: backgroundSelector.conflictHint || qsTr("选择纯色、封面效果或随专辑配色变化的动态背景")
        PlaybackBackgroundSelect {
            id: backgroundSelector
            appearance: section.appearance
            implicitWidth: 180
        }
    }
    SettingsDivider {
        visible: section.appearance.dynamicBackground
    }
    SettingsRow {
        visible: section.appearance.dynamicBackground
        heading: qsTr("背景帧率")
        description: qsTr("选择“不限制”时，动态背景跟随屏幕刷新率，可能增加耗电")
        EchoSelect {
            objectName: "playbackBackgroundFps"
            Accessible.name: qsTr("背景帧率")
            colors: Theme.floating
            implicitWidth: 180
            options: [
                {
                    label: qsTr("30 FPS"),
                    value: 30
                },
                {
                    label: qsTr("60 FPS"),
                    value: 60
                },
                {
                    label: qsTr("不限制"),
                    value: 0
                }
            ]
            value: section.appearance.backgroundFps
            onValueEdited: nextValue => section.appearance.backgroundFps = nextValue
        }
    }
    SettingsDivider {
        visible: section.appearance.backgroundStyle === "flow"
    }
    SettingsRow {
        visible: section.appearance.backgroundStyle === "flow"
        heading: qsTr("低频脉动")
        description: qsTr("让背景随音乐低频轻微缩放")
        EchoSwitch {
            colors: Theme.floating
            checked: section.appearance.bassPulse
            onToggled: section.appearance.bassPulse = checked
        }
    }
    SettingsDivider {
        visible: section.appearance.dynamicBackground
    }
    SettingsRow {
        visible: section.appearance.dynamicBackground
        heading: qsTr("暂停时冻结背景")
        EchoSwitch {
            colors: Theme.floating
            checked: section.appearance.freezeOnPause
            onToggled: section.appearance.freezeOnPause = checked
        }
    }
}
