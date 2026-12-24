pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Playback

EchoDialog {
    id: dialog
    objectName: "lyricCopyDialog"
    required property PlaybackService playback
    readonly property bool compactFooter: width < 400
    heading: qsTr("复制歌词")
    preferredWidth: 560
    width: Math.min(preferredWidth, placementItem ? placementItem.width / uiScale * .92 : preferredWidth)
    windowHeightMargin: 96
    onAboutToShow: selection.start(playback)
    LyricCopyModel {
        id: selection
    }
    component CopyTool: EchoButton {
        id: tool
        size: EchoControlSize.Compact
        implicitWidth: implicitHeight
        leftPadding: 0
        rightPadding: 0
        colors: Theme.floating
        font: Theme.font(12, Theme.boldWeight)
        Accessible.checkable: !glyph
        Accessible.checked: accent
        EchoToolTip {
            parent: tool
            text: tool.Accessible.name
            requestedVisible: tool.hovered
        }
    }
    component CheckMark: EchoCheckBox {
        Layout.preferredWidth: 22
        Layout.preferredHeight: 22
        colors: Theme.floating
        // The entire row owns the interaction and accessibility state.
        enabled: false
        opacity: 1
        Accessible.ignored: true
    }
    body: Component {
        Item {
            implicitHeight: toolbar.implicitHeight + 28 + divider.implicitHeight + Math.min(360, (dialog.placementItem ? dialog.placementItem.height / dialog.uiScale : 800) * .44)
            ColumnLayout {
                anchors.fill: parent
                spacing: 14
                RowLayout {
                    id: toolbar
                    Layout.fillWidth: true
                    spacing: 6
                    EchoActionButton {
                        id: all
                        objectName: "lyricCopyAll"
                        enabled: selection.hasLines
                        readonly property int stateValue: !selection.selectedCount ? Qt.Unchecked : selection.selectedCount === lines.count ? Qt.Checked : Qt.PartiallyChecked
                        leftPadding: 8
                        rightPadding: 8
                        topPadding: 2
                        bottomPadding: 2
                        opacity: enabled ? 1 : 0.6
                        Accessible.role: Accessible.CheckBox
                        Accessible.checkable: true
                        Accessible.checked: stateValue === Qt.Checked
                        Accessible.name: qsTr("全选歌词，已选 %1/%2").arg(selection.selectedCount).arg(lines.count)
                        onClicked: selection.toggleAll()
                        background: Rectangle {
                            radius: Theme.controlRadius
                            color: "transparent"
                            border.width: all.visualFocus ? 1 : 0
                            border.color: Theme.floating.accent
                        }
                        contentItem: RowLayout {
                            spacing: 12
                            CheckMark {
                                checkState: all.stateValue
                            }
                            EchoTextLine {
                                text: selection.selectedCount + "/" + lines.count
                                font: Theme.font(18, Theme.boldWeight)
                                lineHeight: font.pixelSize * 1.2
                                color: Theme.floatingText
                            }
                        }
                    }
                    Item {
                        Layout.fillWidth: true
                    }
                    CopyTool {
                        objectName: "lyricCopyTranslation"
                        visible: dialog.playback.lyrics.hasTranslation
                        text: qsTr("译")
                        Accessible.name: qsTr("翻译")
                        accent: selection.translation
                        onClicked: selection.translation = !selection.translation
                    }
                    CopyTool {
                        objectName: "lyricCopyRomanization"
                        visible: dialog.playback.lyrics.hasRomanization
                        text: qsTr("音")
                        Accessible.name: qsTr("音译")
                        accent: selection.romanization
                        onClicked: selection.romanization = !selection.romanization
                    }
                    CopyTool {
                        objectName: "lyricCopyLocate"
                        Layout.leftMargin: 2
                        visible: selection.currentRow >= 0
                        glyph: "current-location"
                        Accessible.name: qsTr("回到当前行")
                        accent: false
                        onClicked: {
                            selection.selectCurrent();
                            lines.centerCurrent(true);
                        }
                    }
                }
                EchoDivider {
                    id: divider
                    Layout.fillWidth: true
                    lineColor: Theme.floating.subtleBorder
                }
                ListView {
                    id: lines
                    objectName: "lyricCopyLines"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.minimumHeight: 0
                    clip: true
                    spacing: 2
                    boundsBehavior: Flickable.StopAtBounds
                    EchoWheelScroll.enabled: true
                    EchoWheelScroll.motionEnabled: Theme.store.motionEnabled
                    reuseItems: true
                    EchoViewPoolGuard {
                        targetView: lines
                    }
                    model: selection
                    property int pendingCenter: -1
                    function centerCurrent(smooth: bool): void {
                        pendingCenter = -1;
                        forceLayout();
                        const row = selection.currentRow;
                        if (row < 0) {
                            positionViewAtBeginning();
                            return;
                        }
                        const item = itemAtIndex(row);
                        if (smooth && item && !EchoWheelScroll.running)
                            EchoWheelScroll.scrollBy(item.y + (item.height - height) / 2 - contentY);
                        else {
                            positionViewAtIndex(row, ListView.Center);
                            pendingCenter = row;
                        }
                    }
                    // Wrapped delegates can change the estimated prefix height
                    // during polish. Recenter just this request once after layout.
                    Connections {
                        target: lines.pendingCenter >= 0 ? lines.Window.window : null
                        function onFrameSwapped() {
                            const row = lines.pendingCenter;
                            lines.pendingCenter = -1;
                            if (!lines.moving && row >= 0 && row < lines.count) {
                                lines.forceLayout();
                                lines.positionViewAtIndex(row, ListView.Center);
                            }
                        }
                    }
                    function cancelCenter(): void {
                        initialCenter.stop();
                        pendingCenter = -1;
                    }
                    EchoWheelScroll.onDiscreteWheelHandled: cancelCenter()
                    onMovementStarted: cancelCenter()
                    Timer {
                        id: initialCenter
                        interval: 0
                        running: true
                        onTriggered: lines.centerCurrent(false)
                    }
                    Connections {
                        target: selection
                        function onModelReset() {
                            lines.pendingCenter = -1;
                            initialCenter.restart();
                        }
                    }
                    EchoTextLine {
                        anchors.centerIn: parent
                        visible: !lines.count
                        text: qsTr("暂无可复制的歌词")
                        font: Theme.font(13, Theme.regularWeight)
                        color: Theme.floatingSecondaryText
                    }
                    delegate: EchoActionButton {
                        id: line
                        required property int index
                        required property bool selected
                        required property list<string> parts
                        readonly property bool current: index === selection.currentRow
                        objectName: "lyricCopyLine-" + index
                        width: lines.width
                        leftPadding: 8
                        rightPadding: 8
                        topPadding: 10
                        bottomPadding: 10
                        Accessible.role: Accessible.CheckBox
                        Accessible.checkable: true
                        Accessible.checked: selected
                        Accessible.name: parts.join("\n")
                        onClicked: selection.toggle(index)
                        background: Rectangle {
                            radius: Theme.itemRadius
                            color: line.selected ? Theme.withAlpha(Theme.floating.accent, .09) : line.hovered ? Theme.floating.hover : "transparent"
                            border.color: Theme.floating.accent
                            border.width: line.visualFocus ? 1 : 0
                        }
                        contentItem: RowLayout {
                            spacing: 12
                            CheckMark {
                                Layout.alignment: Qt.AlignTop
                                checked: line.selected
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                spacing: 3
                                Repeater {
                                    model: line.parts
                                    EchoTextLine {
                                        required property int index
                                        required property string modelData
                                        Layout.fillWidth: true
                                        Layout.minimumWidth: 0
                                        text: modelData
                                        wrap: true
                                        font: index ? Theme.font(13, Theme.regularWeight) : Theme.font(14, line.current ? Theme.semiboldWeight : Theme.mediumWeight)
                                        lineHeight: font.pixelSize * (index ? 1.45 : 1.5)
                                        color: index ? Theme.floatingSecondaryText : line.current ? Theme.floatingAccentText : Theme.floatingText
                                    }
                                }
                            }
                            EchoTag {
                                visible: line.current
                                text: qsTr("当前")
                                colors: Theme.floating
                                tone: EchoTag.Accent
                                size: EchoTag.Small
                                radius: height / 2
                                borderVisible: false
                            }
                        }
                    }
                    ScrollBar.vertical: EchoPopupScrollBar {
                        surface: dialog
                        view: lines
                        onPressedChanged: if (pressed)
                            lines.cancelCenter()
                    }
                }
            }
        }
    }
    component FooterButton: EchoButton {
        colors: Theme.floating
        glyphSpacing: 6
        leftPadding: EchoControlSize.buttonPaddingFor(dialog.compactFooter ? EchoControlSize.Small : size)
    }
    footerContent: Component {
        RowLayout {
            spacing: 0
            FooterButton {
                objectName: "lyricCopyAllButton"
                accent: false
                glyph: "copy"
                text: qsTr("复制全部")
                enabled: selection.hasLines
                onClicked: {
                    if (selection.copyAll())
                        dialog.close();
                }
            }
            Item {
                Layout.fillWidth: true
                Layout.minimumWidth: 6
            }
            FooterButton {
                objectName: "lyricCopyCancel"
                accent: false
                text: qsTr("取消")
                onClicked: dialog.close()
            }
            FooterButton {
                objectName: "lyricCopyConfirm"
                Layout.leftMargin: dialog.compactFooter ? 6 : 12
                glyph: "copy"
                text: qsTr("复制已选（%1）").arg(selection.selectedCount)
                enabled: selection.selectedCount > 0
                onClicked: {
                    if (selection.copy())
                        dialog.close();
                }
            }
        }
    }
}
