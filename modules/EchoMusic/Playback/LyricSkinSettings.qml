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
    property bool ktvMode: false
    property bool fullCover: false
    readonly property LyricSkinStyle textStyle: fullCover ? appearance.fullCoverStyle : ktvMode ? appearance.ktv : simpleMode ? appearance.simple : appearance
    property color coverColor: "#0071e3"
    property real uiScale: 1
    spacing: 18
    LyricSkinSection {
        heading: qsTr("视频")
        visible: settings.ktvMode
        LyricSkinToggleRow {
            heading: qsTr("KTV 背景视频")
            hint: qsTr("登录并开启动效后，优先显示 MV，其次是背景视频")
            checked: settings.appearance.ktvVideoEnabled
            onToggled: value => settings.appearance.ktvVideoEnabled = value
        }
        LyricSkinSettingRow {
            heading: qsTr("视频清晰度")
            enabled: settings.appearance.ktvVideoEnabled
            action: Component {
                EchoSelect {
                    colors: Theme.floating
                    Accessible.name: qsTr("视频清晰度")
                    options: [
                        {
                            label: qsTr("标清"),
                            value: 1
                        },
                        {
                            label: qsTr("高清"),
                            value: 2
                        },
                        {
                            label: qsTr("超清"),
                            value: 3
                        },
                        {
                            label: qsTr("原画"),
                            value: 4
                        }
                    ]
                    value: settings.appearance.ktvQuality
                    onValueEdited: nextValue => settings.appearance.ktvQuality = nextValue
                }
            }
        }
        LyricSkinSettingRow {
            heading: qsTr("视频填充方式")
            enabled: settings.appearance.ktvVideoEnabled
            action: Component {
                EchoSelect {
                    objectName: "ktvVideoFitSelect"
                    colors: Theme.floating
                    Accessible.name: qsTr("视频填充方式")
                    options: [
                        {
                            label: qsTr("铺满窗口"),
                            value: false
                        },
                        {
                            label: qsTr("完整显示"),
                            value: true
                        }
                    ]
                    value: settings.appearance.ktvVideoFit
                    onValueEdited: nextValue => settings.appearance.ktvVideoFit = nextValue
                }
            }
        }
    }
    LyricStyleSections {
        id: styleSections
        appearance: settings.appearance
        textStyle: settings.textStyle
        coverColor: settings.coverColor
        uiScale: settings.uiScale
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
            visible: !settings.fullCover && !settings.simpleMode && !settings.ktvMode
            objectName: "coverInteraction"
            heading: qsTr("封面交互")
            hint: qsTr("为封面添加压花玻璃效果，移动鼠标时倾斜，按住左键时下压")
            checked: settings.appearance.coverInteraction
            onToggled: value => settings.appearance.coverInteraction = value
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
            enabled: settings.fullCover ? settings.appearance.fullCoverCustomized : settings.textStyle.customized || settings.ktvMode && (!settings.appearance.ktvVideoEnabled || settings.appearance.ktvQuality !== 2 || settings.appearance.ktvVideoFit)
            onClicked: {
                if (settings.ktvMode) {
                    settings.appearance.ktvVideoEnabled = true;
                    settings.appearance.ktvQuality = 2;
                    settings.appearance.ktvVideoFit = false;
                }
                if (settings.fullCover)
                    settings.appearance.resetFullCover();
                else
                    settings.textStyle.resetSkin();
            }
        }
    }
    function closePopups(): void {
        styleSections.closePopups();
    }
}
