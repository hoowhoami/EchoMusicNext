pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Theme
import EchoMusic.Controls
import EchoMusic.Playback

ColumnLayout {
    id: form
    required property LyricAppearance appearance
    readonly property LyricPortraitAppearance settings: appearance.portrait
    property color coverColor: "#0071e3"
    property real uiScale: 1
    spacing: 18
    LyricSkinSection {
        heading: qsTr("写真背景")
        LyricSkinRangeRow {
            heading: qsTr("背景透明度")
            valueLabel: value + "%"
            value: form.settings.backdropOpacity
            from: 10
            to: 100
            stepSize: 5
            onMoved: value => form.settings.backdropOpacity = value
        }
        LyricSkinToggleRow {
            heading: qsTr("自动轮播")
            hint: qsTr("有多张写真时自动切换")
            checked: form.settings.carouselEnabled
            onToggled: value => form.settings.carouselEnabled = value
        }
        LyricSkinRangeRow {
            visible: form.settings.carouselEnabled
            heading: qsTr("轮播间隔")
            valueLabel: value + qsTr(" 秒")
            value: form.settings.carouselInterval
            from: 5
            to: 60
            stepSize: 5
            onMoved: value => form.settings.carouselInterval = value
        }
        LyricSkinToggleRow {
            heading: qsTr("无写真时展示封面")
            hint: qsTr("使用歌曲封面填充背景")
            checked: form.settings.fallbackCover
            onToggled: value => form.settings.fallbackCover = value
        }
    }
    LyricSkinSection {
        heading: qsTr("自动收起")
        LyricSkinToggleRow {
            heading: qsTr("歌词自动收起")
            hint: qsTr("无操作后保留当前句与翻译、音译")
            checked: form.settings.autoCollapse
            onToggled: value => form.settings.autoCollapse = value
        }
        LyricSkinRangeRow {
            visible: form.settings.autoCollapse
            heading: qsTr("收起延迟")
            valueLabel: value + qsTr(" 秒")
            value: form.settings.collapseDelay
            from: 5
            to: 60
            stepSize: 1
            onMoved: value => form.settings.collapseDelay = value
        }
        LyricSkinToggleRow {
            visible: form.settings.autoCollapse
            heading: qsTr("收起时隐藏控制栏")
            hint: qsTr("移动鼠标恢复操作")
            checked: form.settings.hideControls
            onToggled: value => form.settings.hideControls = value
        }
    }
    LyricStyleSections {
        id: styleSections
        appearance: form.appearance
        textStyle: form.settings
        coverColor: form.coverColor
        uiScale: form.uiScale
    }
    EchoSoftButton {
        objectName: "resetPortraitSkin"
        Layout.alignment: Qt.AlignRight
        text: qsTr("恢复全部默认")
        colors: Theme.floating
        enabled: form.settings.customized
        onClicked: form.settings.reset()
    }
    function closePopups(): void {
        styleSections.closePopups();
    }
}
