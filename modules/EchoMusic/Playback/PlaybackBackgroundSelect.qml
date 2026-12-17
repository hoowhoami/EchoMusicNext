pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Playback

EchoSelect {
    id: selector
    property bool opaqueBackground: false
    readonly property string conflictHint: !opaqueBackground && (Theme.store.windowFrosted || Theme.store.transparency > 95) ? qsTr("窗口透明度大于 95 或已开启窗口毛玻璃时，暂不可调节背景样式") : ""
    enabled: !conflictHint.length
    required property LyricAppearance appearance
    objectName: "playbackBackgroundStyle"
    Accessible.name: qsTr("背景样式")
    colors: Theme.floating
    options: [
        {
            label: qsTr("纯色"),
            value: "solid"
        },
        {
            label: qsTr("封面模糊"),
            value: "mesh"
        },
        {
            label: qsTr("封面柔焦"),
            value: "soft"
        },
        {
            label: qsTr("律动"),
            value: "flow"
        },
        {
            label: qsTr("流沙"),
            value: "sand"
        },
        {
            label: qsTr("极光"),
            value: "aurora"
        },
        {
            label: qsTr("水光"),
            value: "water"
        },
        {
            label: qsTr("星河"),
            value: "galaxy"
        },
        {
            label: qsTr("沙丘"),
            value: "dunes"
        }
    ]
    value: appearance.backgroundStyle
    onValueEdited: nextValue => appearance.backgroundStyle = nextValue
}
