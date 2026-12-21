pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Shell
import EchoMusic.Playback

// A screen-bounded window keeps a long title and all actions accessible even
// when the lyric host itself has shrunk to a single line.
EchoAnchoredPopup {
    id: popup
    objectName: "desktopLyricMorePopup"
    required property PlaybackService playback
    required property FloatingPlayerController service
    required property string track
    required property bool showSkips
    required property bool showTexts
    required property bool showOffsets
    required property bool showLock
    required property bool showClose
    popupType: Popup.Window
    screenBounded: true
    preferAbove: true
    // When there is no room above, open next to the toolbar if possible.
    // Let the shared screen bounds handle the remaining edges and short screens.
    side: aboveSpace < implicitHeight && placementRect.x + placementRect.width - edge >= anchorRect.x + anchorRect.width + sideOffset + width ? EchoAnchoredPopup.Beside : EchoAnchoredPopup.BelowOrAbove
    preferredWidth: Math.max(276, offsetRow.implicitWidth + leftPadding + rightPadding + 20)
    maximumHeight: placementHeight
    implicitHeight: rows.implicitHeight + topPadding + bottomPadding

    component MenuRow: EchoActionButton {
        id: row
        required property string glyph
        Layout.fillWidth: true
        implicitHeight: Math.ceil(Math.max(38, contentItem.implicitHeight + 12))
        padding: 6
        horizontalPadding: 10
        font: Theme.font(13, Theme.mediumWeight)
        contentItem: EchoButtonContent {
            glyph: row.glyph
            glyphSize: 18
            spacing: 10
            text: row.text
            font: row.font
            wrap: true
            horizontalAlignment: Qt.AlignLeft
            color: Theme.floating.text
            iconColor: Theme.floating.iconSecondary
        }
        background: Rectangle {
            color: row.down ? Theme.floating.neutralPressed : row.hovered ? Theme.floating.hover : "transparent"
            radius: Theme.controlRadius
            border.width: row.visualFocus ? 1 : 0
            border.color: Theme.floating.accent
        }
    }
    component LanguageRow: MenuRow {
        id: language
        required property bool active
        rightPadding: toggle.implicitWidth + 20
        Accessible.role: Accessible.CheckBox
        Accessible.checked: active
        EchoSwitch {
            id: toggle
            objectName: language.objectName + "Switch"
            anchors.right: parent.right
            anchors.rightMargin: 10
            anchors.verticalCenter: parent.verticalCenter
            compact: true
            colors: Theme.floating
            focusPolicy: Qt.NoFocus
            Accessible.ignored: true
            checked: language.active
            onToggled: language.clicked()
        }
    }
    component SectionDivider: EchoDivider {
        Layout.fillWidth: true
        Layout.leftMargin: 10
        Layout.rightMargin: 10
        Layout.topMargin: 5
        Layout.bottomMargin: 5
        lineColor: Theme.floating.surfaceOutline
    }
    component OffsetButton: EchoIconButton {
        implicitWidth: 30
        implicitHeight: 30
        padding: 7
        colors: Theme.floating
        disabledOpacity: 0.35
    }
    contentItem: Flickable {
        id: viewport
        contentWidth: width
        contentHeight: rows.implicitHeight
        boundsBehavior: Flickable.StopAtBounds
        flickableDirection: Flickable.VerticalFlick
        clip: true
        ScrollBar.vertical: EchoPopupScrollBar {
            surface: popup
            view: viewport
            resourceActive: popup.visible
        }
        ColumnLayout {
            id: rows
            width: viewport.width
            spacing: 0
            EchoTextLine {
                objectName: "desktopLyricMenuTrack"
                visible: text.length > 0
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.margins: 10
                font: Theme.font(13, Theme.semiboldWeight)
                color: Theme.floating.text
                wrap: true
                text: popup.track
            }
            MenuRow {
                objectName: "desktopLyricMenuPrevious"
                glyph: "player-skip-back"
                visible: popup.showSkips
                text: qsTr("上一首")
                onClicked: popup.playback.previous()
            }
            MenuRow {
                objectName: "desktopLyricMenuNext"
                glyph: "player-skip-forward"
                visible: popup.showSkips
                text: qsTr("下一首")
                onClicked: popup.playback.next()
            }
            SectionDivider {
                visible: popup.showSkips || popup.track.length > 0
            }
            MenuRow {
                objectName: "desktopLyricMenuSource"
                glyph: "list"
                text: qsTr("选择歌词")
                onClicked: {
                    popup.close();
                    popup.service.selectLyrics();
                }
            }
            LanguageRow {
                objectName: "desktopLyricMenuTranslation"
                glyph: "text-plus"
                visible: popup.showTexts && popup.playback.lyrics.hasTranslation
                text: qsTr("翻译")
                active: popup.playback.lyricText.wantTranslation
                onClicked: popup.playback.lyricText.wantTranslation = !active
            }
            LanguageRow {
                objectName: "desktopLyricMenuRomanization"
                glyph: "typography"
                visible: popup.showTexts && popup.playback.lyrics.hasRomanization
                text: qsTr("音译")
                active: popup.playback.lyricText.wantRomanization
                onClicked: popup.playback.lyricText.wantRomanization = !active
            }
            RowLayout {
                id: offsetRow
                Layout.fillWidth: true
                Layout.leftMargin: 10
                Layout.rightMargin: 10
                Layout.minimumHeight: 40
                visible: popup.showOffsets
                spacing: 6
                EchoIcon {
                    Layout.preferredWidth: 18
                    Layout.preferredHeight: 18
                    Layout.rightMargin: 4
                    name: "clock"
                    color: Theme.floating.iconSecondary
                }
                EchoTextLine {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    objectName: "desktopLyricMenuOffsetLabel"
                    text: qsTr("歌词偏移")
                    font: Theme.font(13, Theme.mediumWeight)
                    color: Theme.floating.text
                }
                Rectangle {
                    implicitWidth: stepper.implicitWidth
                    implicitHeight: stepper.implicitHeight
                    radius: Theme.controlRadius
                    color: Theme.floating.mutedSurface
                    RowLayout {
                        id: stepper
                        spacing: 0
                        OffsetButton {
                            objectName: "desktopLyricMenuMinus"
                            glyph: "minus"
                            text: qsTr("歌词后退 %1 秒").arg(popup.playback.lyricText.offsetStep)
                            onClicked: popup.playback.lyricText.adjustTrackOffset(-1)
                        }
                        EchoTextLine {
                            Layout.preferredWidth: Math.max(52, font.pixelSize * 4.5)
                            text: qsTr("%1 秒").arg(popup.playback.lyricText.trackOffsetMs / 1000)
                            fillTextWidth: true
                            horizontalAlignment: Text.AlignHCenter
                            font: Theme.font(12, Theme.mediumWeight)
                            color: Theme.floating.text
                        }
                        OffsetButton {
                            objectName: "desktopLyricMenuPlus"
                            glyph: "plus"
                            text: qsTr("歌词前进 %1 秒").arg(popup.playback.lyricText.offsetStep)
                            onClicked: popup.playback.lyricText.adjustTrackOffset(1)
                        }
                    }
                }
                OffsetButton {
                    objectName: "desktopLyricMenuReset"
                    glyph: "refresh"
                    text: qsTr("重置单曲偏移")
                    enabled: popup.playback.lyricText.trackOffsetMs !== 0
                    onClicked: popup.playback.lyricText.resetTrackOffset()
                }
            }
            SectionDivider {}
            MenuRow {
                objectName: "desktopLyricMenuSettings"
                glyph: "settings"
                text: qsTr("桌面歌词设置")
                onClicked: {
                    popup.close();
                    popup.service.openSettings();
                }
            }
            MenuRow {
                objectName: "desktopLyricMenuLock"
                glyph: "lock"
                visible: popup.showLock
                text: qsTr("锁定桌面歌词")
                onClicked: {
                    popup.close();
                    popup.service.locked = true;
                }
            }
            MenuRow {
                objectName: "desktopLyricMenuClose"
                glyph: "x"
                visible: popup.showClose
                text: qsTr("关闭桌面歌词")
                onClicked: popup.service.desktopEnabled = false
            }
        }
    }
}
