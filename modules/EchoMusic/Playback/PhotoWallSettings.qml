pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Theme
import EchoMusic.Controls
import EchoMusic.Playback

ColumnLayout {
    id: form
    required property LyricAppearance appearance
    required property color coverColor
    required property real uiScale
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
    LyricSkinSection {
        heading: qsTr("画布")
        LyricSkinSettingRow {
            heading: qsTr("画质")
            hint: qsTr("单击聚焦，双击播放，右键切换漫游。拖动或双指滑动平移，滚轮或捏合缩放。")
            action: Component {
                EchoSelect {
                    objectName: "photoWallQuality"
                    Accessible.name: qsTr("画质")
                    colors: Theme.floating
                    options: [
                        {
                            label: qsTr("自动"),
                            value: "auto"
                        },
                        {
                            label: qsTr("极高"),
                            value: "ultra"
                        },
                        {
                            label: qsTr("高"),
                            value: "high"
                        },
                        {
                            label: qsTr("中"),
                            value: "medium"
                        },
                        {
                            label: qsTr("低"),
                            value: "low"
                        },
                        {
                            label: qsTr("极简"),
                            value: "minimal"
                        }
                    ]
                    value: form.appearance.wallQuality
                    onValueEdited: nextValue => form.appearance.wallQuality = nextValue
                }
            }
        }
        LyricSkinRangeRow {
            objectName: "photoWallSpeed"
            heading: qsTr("漂移速度")
            from: 0
            to: 3
            stepSize: 0.1
            value: form.appearance.wallSpeed
            valueLabel: value.toFixed(1) + "×"
            onMoved: value => form.appearance.wallSpeed = value
        }
        LyricSkinRangeRow {
            objectName: "photoWallCardScale"
            heading: qsTr("卡片大小")
            from: 0.7
            to: 1.4
            stepSize: 0.05
            value: form.appearance.wallCardScale
            valueLabel: Math.round(value * 100) + "%"
            onMoved: value => form.appearance.wallCardScale = value
        }
        LyricSkinRangeRow {
            objectName: "photoWallLift"
            heading: qsTr("悬停抬升")
            from: 0
            to: 24
            stepSize: 2
            value: form.appearance.wallLift
            valueLabel: Math.round(value) + " px"
            onMoved: value => form.appearance.wallLift = value
        }
    }
    LyricStyleSections {
        id: styleSections
        appearance: form.appearance
        textStyle: form.appearance.wallStyle
        coverColor: form.coverColor
        uiScale: form.uiScale
    }
    EchoSoftButton {
        objectName: "photoWallReset"
        Layout.alignment: Qt.AlignRight
        text: qsTr("恢复全部默认")
        colors: Theme.floating
        enabled: form.appearance.wallStyle.customized || form.appearance.wallQuality !== "auto" || form.appearance.wallSpeed !== 1 || form.appearance.wallCardScale !== 1 || form.appearance.wallLift !== 12 || form.appearance.wallSource !== "queue" || form.appearance.wallImages !== "covers"
        onClicked: {
            form.appearance.wallStyle.resetSkin();
            form.appearance.wallQuality = "auto";
            form.appearance.wallSpeed = 1;
            form.appearance.wallCardScale = 1;
            form.appearance.wallLift = 12;
            form.appearance.wallSource = "queue";
            form.appearance.wallImages = "covers";
        }
    }
    function closePopups(): void {
        styleSections.closePopups();
    }
}
