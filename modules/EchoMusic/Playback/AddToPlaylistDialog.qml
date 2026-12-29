pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQml.Models
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Playback

EchoDialog {
    id: dialog
    objectName: "addToPlaylistDialog"
    required property PlaybackLibraryActions actions
    heading: qsTr("添加到")
    preferredWidth: 420
    readonly property real targetSpacing: 10
    readonly property real sectionHeight: Math.max(28, Math.ceil(sectionMetrics.height) + 8)
    // Count only visible targets plus persistent headers, never ListView estimates.
    readonly property real targetViewportHeight: dialog.actions.visibleTargetCount * 40 + Math.max(0, dialog.actions.visibleTargetCount + dialog.actions.sectionCount - 1) * dialog.targetSpacing + dialog.actions.sectionCount * dialog.sectionHeight
    flushBody: true
    headerActions: Component {
        RowLayout {
            spacing: 8
            EchoTextTagRow {
                objectName: "addToMultipleLabel"
                lineHeight: 20
                text: qsTr("多选")
                font: Theme.font(12, Theme.semiboldWeight)
                color: Theme.floatingSecondaryText
            }
            EchoSwitch {
                objectName: "addToMultipleSwitch"
                compact: true
                checked: dialog.actions.multiple
                enabled: !dialog.actions.busy && !dialog.actions.hasFailures
                Accessible.name: qsTr("多选模式")
                onToggled: dialog.actions.multiple = checked
            }
        }
    }
    FontMetrics {
        id: sectionMetrics
        font: Theme.font(11, Theme.semiboldWeight)
    }
    body: Component {
        ColumnLayout {
            spacing: 10
            RowLayout {
                visible: dialog.actions.queueActionsVisible
                uniformCellSizes: true
                Layout.fillWidth: true
                Layout.rightMargin: 24
                Layout.fillHeight: false
                spacing: 10
                EchoSoftButton {
                    id: playNext
                    objectName: "addToPlayNext"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.preferredHeight: 40
                    colors: Theme.floating
                    glyph: "player-skip-forward"
                    text: qsTr("下一首播放")
                    enabled: dialog.actions.queueActionsAvailable
                    onClicked: dialog.actions.enqueuePrepared(true)
                    EchoToolTip {
                        parent: playNext
                        requestedVisible: playNext.hovered && playNext.enabled
                        text: qsTr("插到候播最前面，不打断当前播放")
                    }
                }
                EchoSoftButton {
                    id: enqueue
                    objectName: "addToEnqueue"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.preferredHeight: 40
                    colors: Theme.floating
                    glyph: "playlist-add"
                    text: qsTr("排队候播")
                    enabled: dialog.actions.queueActionsAvailable
                    onClicked: dialog.actions.enqueuePrepared(false)
                    EchoToolTip {
                        parent: enqueue
                        requestedVisible: enqueue.hovered && enqueue.enabled
                        text: qsTr("接在已有候播歌曲后面，不打断当前播放")
                    }
                }
            }
            EchoBoundedListView {
                id: targets
                objectName: "playlistAddTargets"
                Layout.fillWidth: true
                Layout.fillHeight: true
                maximumViewportHeight: Math.min(dialog.targetViewportHeight, Math.max(0, dialog.bodyHeightLimit - (dialog.actions.queueActionsVisible ? 50 : 0)))
                minimumViewportHeight: Math.min(80, dialog.targetViewportHeight)
                Layout.minimumHeight: minimumViewportHeight
                clip: true
                reuseItems: true
                boundsBehavior: Flickable.StopAtBounds
                cacheBuffer: 240
                spacing: dialog.targetSpacing
                model: dialog.actions.visibleTargets
                delegate: DelegateChooser {
                    role: "sectionHeader"
                    DelegateChoice {
                        roleValue: true
                        delegate: EchoActionButton {
                            id: sectionHeader
                            required property string targetKey
                            required property string targetTitle
                            required property bool sectionCollapsed
                            objectName: "addToSection-" + targetKey
                            width: targets.width - 24
                            height: dialog.sectionHeight
                            padding: 0
                            hoverEnabled: true
                            Accessible.name: (sectionCollapsed ? qsTr("展开%1") : qsTr("收起%1")).arg(targetTitle)
                            onClicked: dialog.actions.toggleSection(targetKey)
                            background: null
                            contentItem: EchoButtonContent {
                                text: sectionHeader.targetTitle
                                glyph: sectionHeader.sectionCollapsed ? "chevron-right" : "chevron-down"
                                glyphAfterText: true
                                glyphSize: 10
                                spacing: 6
                                horizontalAlignment: Qt.AlignLeft
                                font: sectionMetrics.font
                                color: sectionHeader.visualFocus ? Theme.accentText : sectionHeader.hovered ? Theme.floatingText : Theme.floatingSecondaryText
                            }
                        }
                    }
                    DelegateChoice {
                        roleValue: false
                        delegate: EchoCardButton {
                            id: target
                            cornerRadius: Theme.itemRadius
                            required property int sourceRow
                            required property string targetKey
                            required property string targetTitle
                            required property string targetSection
                            required property int songCount
                            required property bool selected
                            required property string resultText
                            required property bool failed
                            objectName: "addToTarget-" + targetKey
                            width: targets.width - 24
                            height: 40
                            padding: 0
                            leftPadding: 12
                            rightPadding: 12
                            hoverEnabled: true
                            enabled: !dialog.actions.busy && (!dialog.actions.multiple || !dialog.actions.hasFailures)
                            Accessible.name: targetTitle
                            Accessible.role: dialog.actions.multiple ? Accessible.CheckBox : Accessible.Button
                            Accessible.checked: selected
                            onClicked: dialog.actions.choose(sourceRow)
                            background: Rectangle {
                                id: targetBackground
                                radius: target.cornerRadius
                                color: Theme.withAlpha(Theme.floating.tone, .07)
                                // The pixel-snapped frame keeps row outlines stable
                                // while the window resizes; a Shape path re-tessellates
                                // every frame and visibly jittered here. Solid rows use
                                // the even-odd ring so straight runs stay crisp too.
                                EchoDashedFrame {
                                    anchors.fill: parent
                                    solid: target.targetSection !== qsTr("播放队列")
                                    strokeColor: target.selected || target.hovered ? Theme.accent : Theme.floating.controlBorder
                                    radius: target.cornerRadius
                                }
                            }
                            contentItem: RowLayout {
                                spacing: 6
                                EchoCheckBox {
                                    visible: dialog.actions.multiple
                                    colors: Theme.floating
                                    checked: target.selected
                                    enabled: target.enabled
                                    focusPolicy: Qt.NoFocus
                                    onClicked: dialog.actions.choose(target.sourceRow)
                                }
                                EchoIcon {
                                    visible: target.targetSection === qsTr("播放队列")
                                    name: "list"
                                    color: Theme.floatingText
                                    Layout.preferredWidth: 16
                                    Layout.preferredHeight: 16
                                }
                                EchoTextTagRow {
                                    Layout.fillWidth: true
                                    text: target.targetTitle
                                    fillTextWidth: true
                                    font: Theme.font(13, Theme.semiboldWeight)
                                    color: Theme.floatingText
                                }
                                EchoTextTagRow {
                                    text: !target.failed && target.resultText.length ? target.resultText : qsTr("%1 首").arg(target.songCount)
                                    font: Theme.font(11, Theme.regularWeight)
                                    color: Theme.floatingSecondaryText
                                }
                            }
                        }
                    }
                }
                function fetchVisibleTargets() {
                    if (atYEnd)
                        dialog.actions.fetchMoreTargets();
                }
                onAtYEndChanged: fetchVisibleTargets()
                property Connections pagination: Connections {
                    target: targets
                    function onCountChanged() {
                        Qt.callLater(targets.fetchVisibleTargets);
                    }
                    function onHeightChanged() {
                        Qt.callLater(targets.fetchVisibleTargets);
                    }
                }
                ScrollBar.vertical: EchoPopupScrollBar {
                    surface: dialog
                    view: targets
                }
            }
        }
    }
    footerContent: actions.multiple ? selectionFooter : null
    Component {
        id: selectionFooter
        RowLayout {
            spacing: 8
            EchoCheckBox {
                colors: Theme.floating
                checkState: dialog.actions.selectedCount === 0 ? Qt.Unchecked : dialog.actions.selectedCount === dialog.actions.targetCount ? Qt.Checked : Qt.PartiallyChecked
                enabled: !dialog.actions.busy && !dialog.actions.hasFailures
                Accessible.name: qsTr("全选")
                onClicked: dialog.actions.selectAll(checkState !== Qt.Unchecked)
            }
            Label {
                Layout.fillWidth: true
                text: dialog.actions.selectedCount + "/" + dialog.actions.targetCount
                color: Theme.floatingSecondaryText
                font: Theme.font(11, Theme.regularWeight)
            }
            EchoButton {
                size: EchoControlSize.Standard
                accent: false
                text: qsTr("取消")
                enabled: !dialog.actions.busy
                onClicked: dialog.close()
            }
            EchoButton {
                size: EchoControlSize.Standard
                text: dialog.actions.hasFailures ? qsTr("重试失败项") : qsTr("添加到 %1 个目标").arg(dialog.actions.selectedCount)
                enabled: !dialog.actions.busy && dialog.actions.selectedCount > 0
                onClicked: dialog.actions.submitSelection()
            }
        }
    }
}
