pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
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
    readonly property PlaybackPreferences preferences: playback.preferences
    readonly property TrackTransitionController transition: playback.transition
    readonly property PlaybackAudioControls audio: playback.audioControls
    readonly property list<string> qualityKeys: ["standard", "higher", "flac", "hi_res", "viper_tape", "viper_clear", "viper_atmos"]
    readonly property list<string> transitionKeys: ["automix-pro", "automix-basic", "fade", "gapless", "none"]
    readonly property list<string> descriptions: [qsTr("结合节拍与段落选择衔接位置，自动调整混音"), qsTr("保持歌曲原速，自动选择衔接位置与时长"), qsTr("按设定时长交叠播放，前曲渐弱、后曲渐强"), qsTr("跳过首尾静音，直接衔接下一首"), qsTr("保留完整首尾，播放结束后切换下一首")]
    heading: qsTr("播放体验")
    glyph: "player-play"
    SettingsRow {
        heading: qsTr("播放时载入队列")
        description: qsTr("单击或双击播放歌曲时，选择要载入的歌曲范围")
        EchoSelect {
            objectName: "settingsQueueMode"
            colors: Theme.floating
            implicitWidth: 180
            model: [qsTr("当前歌曲所在列表"), qsTr("仅当前歌曲")]
            currentIndex: section.preferences.queueMode === "single" ? 1 : 0
            onActivated: section.preferences.queueMode = currentIndex === 1 ? "single" : "context"
        }
    }
    SettingsDivider {}
    SettingsRow {
        heading: qsTr("启动时自动播放")
        description: section.preferences.autoPlayOnLaunch ? qsTr("打开应用后自动播放上次的歌曲") : qsTr("打开应用后保持暂停")
        EchoSwitch {
            checked: section.preferences.autoPlayOnLaunch
            Accessible.name: qsTr("启动时自动播放")
            onToggled: section.preferences.autoPlayOnLaunch = checked
        }
    }
    SettingsDivider {}
    SettingsRow {
        heading: qsTr("记住播放进度")
        description: qsTr("普通歌曲只记最近一首。专辑、有声、歌手和歌单分别保存进度，续播时回退 3 秒。")
        EchoSwitch {
            objectName: "settingsRememberProgress"
            checked: section.preferences.rememberProgress
            Accessible.name: qsTr("记住播放进度")
            onToggled: section.preferences.rememberProgress = checked
        }
    }
    ColumnLayout {
        Layout.fillWidth: true
        visible: section.preferences.rememberProgress
        spacing: 20
        SettingsDivider {}
        SettingsRow {
            heading: qsTr("定位后自动续播")
            description: section.preferences.resumeOptions.autoPlay ? qsTr("点击续播记录后，跳到上次听的歌曲并继续播放") : qsTr("点击续播记录后，只定位到上次听的歌曲")
            EchoSwitch {
                objectName: "settingsResumeAutoPlay"
                checked: section.preferences.resumeOptions.autoPlay
                Accessible.name: qsTr("定位后自动续播")
                onToggled: section.preferences.setResumeOption("autoPlay", checked ? 1 : 0)
            }
        }
        SettingsDivider {}
        SettingsRow {
            heading: qsTr("显示续播卡")
            description: qsTr("在选定的页面提示上次听到的位置，关闭后仍可在播放历史中查看")
            EchoSwitch {
                objectName: "settingsResumeCards"
                checked: section.preferences.resumeOptions.enabled
                Accessible.name: qsTr("显示续播卡")
                onToggled: section.preferences.setResumeOption("enabled", checked ? 1 : 0)
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            spacing: 10
            visible: section.preferences.resumeOptions.enabled
            Repeater {
                model: [
                    {
                        key: "search",
                        label: qsTr("搜索结果中显示匹配的续播卡")
                    },
                    {
                        key: "detail",
                        label: qsTr("进入详情页时显示续播卡")
                    },
                    {
                        key: "hint",
                        label: qsTr("在歌曲列表中播放时提示续播")
                    }
                ]
                delegate: SettingsRow {
                    id: option
                    required property var modelData
                    heading: modelData.label
                    EchoSwitch {
                        objectName: "settingsResume-" + option.modelData.key
                        checked: section.preferences.resumeOptions[option.modelData.key]
                        Accessible.name: option.heading
                        onToggled: section.preferences.setResumeOption(option.modelData.key, checked ? 1 : 0)
                    }
                }
            }
            SettingsRow {
                visible: section.preferences.resumeOptions.hint
                heading: qsTr("播放提示停留时间")
                EchoSpinBox {
                    objectName: "settingsResumeSeconds"
                    Accessible.name: qsTr("播放提示停留时间")
                    from: 3
                    to: 60
                    suffix: qsTr("秒")
                    implicitWidth: 130
                    value: section.preferences.resumeOptions.seconds
                    onValueModified: section.preferences.setResumeOption("seconds", Math.round(value))
                }
            }
        }
    }
    SettingsDivider {}
    SettingsRow {
        heading: qsTr("默认音质")
        description: qsTr("歌曲默认使用此音质，当前歌曲单独选择的音质保持不变")
        EchoSelect {
            objectName: "settingsDefaultQuality"
            colors: Theme.floating
            implicitWidth: 180
            model: section.preferences.viperQualityEnabled ? [qsTr("标准品质"), qsTr("HQ 高品质"), qsTr("SQ 无损品质"), qsTr("Hi-Res 品质"), qsTr("蝰蛇母带"), qsTr("蝰蛇超清"), qsTr("蝰蛇全景声")] : [qsTr("标准品质"), qsTr("HQ 高品质"), qsTr("SQ 无损品质"), qsTr("Hi-Res 品质")]
            currentIndex: section.qualityKeys.indexOf(section.preferences.defaultQuality)
            onActivated: section.preferences.defaultQuality = section.qualityKeys[currentIndex]
        }
    }
    SettingsDivider {}
    SettingsRow {
        heading: qsTr("开启蝰蛇音质")
        description: qsTr("显示蝰蛇母带、超清和全景声，仍需歌曲支持及对应权益")
        EchoSwitch {
            checked: section.preferences.viperQualityEnabled
            onToggled: section.preferences.viperQualityEnabled = checked
        }
    }
    SettingsDivider {}
    SettingsRow {
        heading: qsTr("歌曲过渡")
        description: section.playback.enginePreferences.gaplessAudio === "no" ? qsTr("无缝播放关闭时不使用歌曲过渡；可在播放引擎中调整无缝播放") : section.descriptions[section.transitionKeys.indexOf(section.transition.mode)]
        EchoSelect {
            colors: Theme.floating
            objectName: "trackTransitionMode"
            enabled: section.playback.enginePreferences.gaplessAudio !== "no"
            implicitWidth: 180
            model: [qsTr("节奏融合"), qsTr("自然衔接"), qsTr("淡入淡出"), qsTr("跳过首尾静音"), qsTr("关闭")]
            currentIndex: section.transitionKeys.indexOf(section.transition.mode)
            onActivated: section.transition.mode = section.transitionKeys[currentIndex]
        }
    }
    SettingsDivider {
        visible: section.transition.mode === "fade"
    }
    SettingsRow {
        visible: section.transition.mode === "fade"
        heading: qsTr("过渡时长")
        description: qsTr("调整两首歌交叠淡入淡出的时间")
        EchoSpinBox {
            implicitWidth: 180
            suffix: qsTr("秒")
            from: 0
            to: 15
            value: section.transition.fadeSeconds
            onValueModified: section.transition.fadeSeconds = value
        }
    }
    SettingsDivider {
        visible: section.transition.mode === "automix-pro"
    }
    SettingsRow {
        visible: section.transition.mode === "automix-pro"
        heading: qsTr("对齐节拍")
        description: qsTr("将当前歌曲尾声微调到下一首的速度，关闭时保持原速")
        EchoSwitch {
            checked: section.transition.matchTempo
            onToggled: section.transition.matchTempo = checked
        }
    }
    SettingsDivider {}
    SettingsRow {
        heading: qsTr("播放淡入淡出")
        description: qsTr("播放、恢复时淡入，暂停时淡出；歌曲过渡关闭时，手动切歌也使用淡入淡出")
        EchoSwitch {
            objectName: "playbackVolumeFadeSwitch"
            checked: section.preferences.volumeFade
            onToggled: section.preferences.volumeFade = checked
        }
    }
    SettingsDivider {
        visible: section.preferences.volumeFade
    }
    SettingsRow {
        visible: section.preferences.volumeFade
        heading: qsTr("淡入淡出时长")
        description: qsTr("每次淡入或淡出的时长，0 毫秒表示立即切换")
        EchoSlider {
            implicitWidth: 192
            showValue: true
            valueSuffix: "ms"
            from: 0
            to: 3000
            stepSize: 50
            snapMode: Slider.SnapAlways
            objectName: "playbackVolumeFadeDuration"
            value: section.preferences.volumeFadeMs
            onMoved: section.preferences.volumeFadeMs = value
            Accessible.name: qsTr("淡入淡出时长")
        }
    }
    SettingsDivider {}
    SettingsRow {
        heading: qsTr("音量均衡")
        description: qsTr("自动平衡不同歌曲的播放响度")
        EchoSwitch {
            checked: section.audio.volumeNormalization
            onToggled: section.audio.volumeNormalization = checked
        }
    }
    SettingsDivider {
        visible: section.audio.volumeNormalization
    }
    SettingsRow {
        visible: section.audio.volumeNormalization
        heading: qsTr("参考响度")
        description: qsTr("设定歌曲的目标响度；仅对带有响度信息的音源生效")
        statusText: section.audio.normalizationStatus
        EchoSlider {
            objectName: "normalizationReferenceLufs"
            implicitWidth: 192
            showValue: true
            valueSuffix: " LUFS"
            from: -20
            to: -8
            stepSize: 1
            value: section.audio.referenceLufs
            onMoved: section.audio.referenceLufs = value
            Accessible.name: qsTr("参考响度")
        }
    }
    SettingsDivider {}
    SettingsRow {
        id: outputGainRow
        heading: qsTr("输出增益补偿")
        description: qsTr("提高本机音量，增益过高可能失真")
        EchoSlider {
            objectName: "playbackOutputGainSlider"
            implicitWidth: 192
            showValue: true
            valueSuffix: " dB"
            from: 0
            to: 6
            stepSize: 0.1
            snapMode: Slider.SnapAlways
            value: section.audio.outputGainDb
            onMoved: section.audio.outputGainDb = value
            Accessible.name: outputGainRow.heading
        }
    }
    SettingsDivider {}
    SettingsRow {
        heading: qsTr("默认 MV 画质")
        description: qsTr("MV 默认使用此画质，当前 MV 单独选择的画质保持不变")
        EchoSelect {
            objectName: "settingsDefaultMvQuality"
            colors: Theme.floating
            implicitWidth: 180
            model: ["1080P", "720P", "540P", "432P", "270P"]
            readonly property list<string> keys: ["fhd", "hd", "qhd", "sd", "ld"]
            currentIndex: keys.indexOf(section.preferences.defaultMvQuality)
            onActivated: section.preferences.defaultMvQuality = keys[currentIndex]
        }
    }
    SettingsDivider {}
    SettingsRow {
        heading: qsTr("音频播放失败时尝试 MV 音频")
        description: qsTr("普通音频获取或解码失败后，尝试曲库 MV 音轨并从头播放，可能与原曲版本不同")
        EchoSwitch {
            objectName: "settingsMvAudioFallback"
            checked: section.preferences.mvAudioFallbackEnabled
            onToggled: section.preferences.mvAudioFallbackEnabled = checked
        }
    }
    SettingsDivider {}
    DomainAffinitySettings {
        service: section.playback.domainAffinity
        uiScale: section.settings.uiScale
    }
    SettingsDivider {}
    SettingsRow {
        heading: qsTr("自动跳过错误")
        description: qsTr("播放失败时停留在当前歌曲，并按设定延迟自动尝试下一首")
        EchoSwitch {
            objectName: "settingsAutoNext"
            checked: section.preferences.autoNext
            onToggled: section.preferences.autoNext = checked
        }
    }
    SettingsDivider {
        visible: section.preferences.autoNext
    }
    SettingsRow {
        visible: section.preferences.autoNext
        heading: qsTr("失败后切换延迟")
        description: qsTr("给用户留出确认失败状态的时间，再自动切换")
        EchoSpinBox {
            objectName: "settingsAutoNextDelay"
            colors: Theme.floating
            implicitWidth: 180
            from: 0
            to: 600
            stepSize: 1
            suffix: qsTr("秒")
            value: section.preferences.autoNextDelaySeconds
            Accessible.name: qsTr("失败后切换延迟")
            onValueModified: section.preferences.autoNextDelaySeconds = value
        }
    }
    SettingsDivider {
        visible: section.preferences.autoNext
    }
    SettingsRow {
        visible: section.preferences.autoNext
        heading: qsTr("最大自动切换次数")
        description: qsTr("连续失败时最多自动尝试的次数，避免无限跳歌")
        EchoSpinBox {
            objectName: "settingsAutoNextMaxAttempts"
            colors: Theme.floating
            implicitWidth: 180
            from: 1
            to: 999
            suffix: qsTr("次")
            value: section.preferences.autoNextMaxAttempts
            Accessible.name: qsTr("最大自动切换次数")
            onValueModified: section.preferences.autoNextMaxAttempts = value
        }
    }
    SettingsDivider {}
    SettingsRow {
        heading: qsTr("防止系统休眠")
        description: qsTr("播放音乐时阻止系统进入睡眠")
        statusText: section.playback.preventSleepError
        EchoSwitch {
            objectName: "settingsPreventSleep"
            checked: section.preferences.preventSleep
            onToggled: section.preferences.preventSleep = checked
        }
    }
}
