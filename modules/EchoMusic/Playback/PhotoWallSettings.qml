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
    EchoSoftButton {
        Layout.alignment: Qt.AlignRight
        text: qsTr("恢复全部默认")
        colors: Theme.floating
        enabled: form.appearance.wallSource !== "queue" || form.appearance.wallImages !== "mixed"
        onClicked: {
            form.appearance.wallSource = "queue";
            form.appearance.wallImages = "mixed";
        }
    }
}
