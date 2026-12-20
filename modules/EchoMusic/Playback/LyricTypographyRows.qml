pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Playback

ColumnLayout {
    id: rows
    required property LyricTypography preferences
    Layout.fillWidth: true
    spacing: 0
    LyricSkinRangeRow {
        objectName: "lyricFontScaleSetting"
        heading: qsTr("字号")
        valueLabel: Math.round(value) + "%"
        from: 70
        to: 140
        stepSize: 10
        snap: true
        value: rows.preferences.fontScale * 100
        onMoved: next => rows.preferences.fontScale = next / 100
    }
    LyricSkinRangeRow {
        objectName: "lyricFontWeightSetting"
        heading: qsTr("字重")
        valueLabel: "W" + value
        from: 100
        to: 900
        stepSize: 100
        snap: true
        value: rows.preferences.fontWeight
        onMoved: next => rows.preferences.fontWeight = next
    }
    LyricSkinRangeRow {
        objectName: "lyricLineSpacingSetting"
        heading: qsTr("歌词句间距")
        hint: qsTr("相邻两句歌词之间的距离，不影响句内换行")
        valueLabel: Math.round(value) + "%"
        from: 50
        to: 200
        stepSize: 10
        snap: true
        value: rows.preferences.lineSpacingScale * 100
        onMoved: next => rows.preferences.lineSpacingScale = next / 100
    }
    LyricSkinRangeRow {
        objectName: "lyricSecondarySpacingSetting"
        heading: qsTr("主副歌词间距")
        hint: qsTr("原文与译文、音译之间的距离")
        valueLabel: Math.round(value) + "%"
        from: 0
        to: 200
        stepSize: 10
        snap: true
        value: rows.preferences.secondarySpacingScale * 100
        onMoved: next => rows.preferences.secondarySpacingScale = next / 100
    }
}
