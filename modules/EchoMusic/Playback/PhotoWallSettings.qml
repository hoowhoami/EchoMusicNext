pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Theme
import EchoMusic.Controls
import EchoMusic.Playback

ColumnLayout {
    id: form
    required property LyricAppearance appearance
    spacing: 18
    component PanKey: EchoSelect {
        colors: Theme.floating
        options: [
            {
                label: qsTr("Shift + 滚轮"),
                value: "shift"
            },
            {
                label: qsTr("Ctrl + 滚轮"),
                value: "ctrl"
            },
            {
                label: Qt.platform.os === "osx" ? qsTr("Option + 滚轮") : qsTr("Alt + 滚轮"),
                value: "alt"
            }
        ]
    }
    LyricSkinSection {
        heading: qsTr("照片墙")
        LyricSkinSettingRow {
            heading: qsTr("歌曲来源")
            action: Component {
                EchoSelect {
                    objectName: "photoWallSource"
                    Accessible.name: qsTr("歌曲来源")
                    colors: Theme.floating
                    options: [
                        {
                            label: qsTr("当前队列"),
                            value: "queue"
                        },
                        {
                            label: qsTr("我最喜爱"),
                            value: "favorites"
                        },
                        {
                            label: qsTr("本机最近播放"),
                            value: "history"
                        }
                    ]
                    value: form.appearance.wallSource
                    onValueEdited: nextValue => form.appearance.wallSource = nextValue
                }
            }
        }
        LyricSkinSettingRow {
            heading: qsTr("图片内容")
            hint: form.appearance.wallImages === "mixed" ? qsTr("中间显示歌手写真，周围显示歌曲封面") : form.appearance.wallImages === "portraits" ? qsTr("无写真时显示歌曲封面") : ""
            action: Component {
                EchoSelect {
                    objectName: "photoWallImages"
                    Accessible.name: qsTr("图片内容")
                    colors: Theme.floating
                    options: [
                        {
                            label: qsTr("混合展示"),
                            value: "mixed"
                        },
                        {
                            label: qsTr("专辑封面"),
                            value: "covers"
                        },
                        {
                            label: qsTr("歌手写真"),
                            value: "portraits"
                        }
                    ]
                    value: form.appearance.wallImages
                    onValueEdited: nextValue => form.appearance.wallImages = nextValue
                }
            }
        }
    }
    LyricSkinSection {
        heading: qsTr("画布交互")
        LyricSkinToggleRow {
            objectName: "photoWallClickPlay"
            heading: qsTr("单击播放")
            hint: checked ? qsTr("单击其他封面直接切歌") : qsTr("单击放大封面，点播放按钮切歌")
            checked: form.appearance.wallClickPlay
            onToggled: value => form.appearance.wallClickPlay = value
        }
        LyricSkinSettingRow {
            heading: qsTr("左右移动")
            hint: qsTr("单独滚动滚轮可缩放画布")
            action: Component {
                PanKey {
                    objectName: "photoWallHorizontalKey"
                    Accessible.name: qsTr("左右移动画布")
                    value: form.appearance.wallHorizontalKey
                    onValueEdited: key => form.appearance.wallHorizontalKey = key
                }
            }
        }
        LyricSkinSettingRow {
            heading: qsTr("上下移动")
            hint: qsTr("选同一个键会互换方向")
            action: Component {
                PanKey {
                    objectName: "photoWallVerticalKey"
                    Accessible.name: qsTr("上下移动画布")
                    value: form.appearance.wallVerticalKey
                    onValueEdited: key => form.appearance.wallVerticalKey = key
                }
            }
        }
    }
    EchoSoftButton {
        objectName: "photoWallReset"
        Layout.alignment: Qt.AlignRight
        text: qsTr("恢复全部默认")
        colors: Theme.floating
        enabled: form.appearance.wallHorizontalKey !== "shift" || form.appearance.wallVerticalKey !== "ctrl" || form.appearance.wallClickPlay || form.appearance.wallSource !== "queue" || form.appearance.wallImages !== "mixed"
        onClicked: {
            form.appearance.wallHorizontalKey = "shift";
            form.appearance.wallVerticalKey = "ctrl";
            form.appearance.wallClickPlay = false;
            form.appearance.wallSource = "queue";
            form.appearance.wallImages = "mixed";
        }
    }
}
