pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Playback

ColumnLayout {
    id: pane
    required property PlaybackAudioControls audio
    required property Popup surface
    property int sourceTab: Math.max(0, sources.indexOf(selectedFile ? selectedFile.source : "local"))
    signal sourcePicked(int index)
    signal plazaRequested(string source)
    readonly property var sources: ["local", "artist", "headphone", "market"]
    readonly property var sourceLabels: [qsTr("本地导入"), qsTr("歌手音效"), qsTr("耳机音效"), qsTr("音效市场")]
    readonly property var files: audio.impulseResponses.filter(file => file.source === sources[sourceTab])
    readonly property var selectedFile: audio.impulseResponses.find(file => file.path === audio.impulseResponse)
    readonly property bool myLibraryContainsActive: audio.impulseEnabled && selectedFile !== undefined
    readonly property bool showingPreset: !myLibraryContainsActive && audio.providerEffectActive
    readonly property bool showingOriginal: !showingPreset && !selectedFile
    spacing: 8
    Rectangle {
        Layout.fillWidth: true
        Layout.leftMargin: 10
        Layout.rightMargin: 10
        Layout.topMargin: -2
        implicitHeight: 59
        radius: Theme.cardRadius
        color: pane.myLibraryContainsActive ? Theme.withAlpha(Theme.floating.accent, 0.07) : Theme.floating.mutedSurface
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 10
            anchors.rightMargin: 10
            anchors.topMargin: 9
            anchors.bottomMargin: 9
            spacing: 12
            ColumnLayout {
                Layout.fillHeight: false
                Layout.fillWidth: true
                spacing: 2
                EchoActionButton {
                    id: currentEffect
                    objectName: "myEffectSummaryTitle"
                    Layout.fillWidth: true
                    implicitHeight: 26
                    padding: 0
                    hoverEnabled: true
                    enabled: pane.myLibraryContainsActive
                    text: {
                        if (pane.showingPreset)
                            return pane.audio.providerPresets.find(preset => preset.id === pane.audio.providerPresetId)?.label || pane.audio.providerName;
                        return pane.showingOriginal ? qsTr("原声") : pane.selectedFile.name;
                    }
                    font: Theme.font(12, Theme.boldWeight)
                    contentItem: EchoTextTagRow {
                        text: currentEffect.text
                        font: currentEffect.font
                        color: pane.myLibraryContainsActive ? Theme.floating.accentText : Theme.floating.text
                        lineHeight: 26
                    }
                    background: Item {}
                    onClicked: pane.sourcePicked(pane.sources.indexOf(pane.selectedFile.source))
                }
                Label {
                    Layout.fillWidth: true
                    objectName: "myEffectSummaryDetail"
                    readonly property string detail: {
                        if (pane.myLibraryContainsActive)
                            return pane.selectedFile.partial ? pane.selectedFile.support_text : pane.sourceLabels[pane.sources.indexOf(pane.selectedFile.source)];
                        if (pane.showingPreset)
                            return qsTr("正在使用 %1").arg(pane.audio.providerName);
                        return pane.showingOriginal ? qsTr("未选择音效") : qsTr("音效已关闭");
                    }
                    text: pane.audio.artistEffectActive ? qsTr("歌手自动启用 · %1").arg(detail) : detail
                    color: Theme.floating.secondaryText
                    font: Theme.font(9, 550)
                    elide: Text.ElideRight
                }
            }
            EchoSwitch {
                objectName: "myEffectEnabledSwitch"
                compact: true
                colors: Theme.floating
                Accessible.name: pane.showingOriginal ? qsTr("原声") : qsTr("启用音效")
                // Original sound is checked only for display. It has no file to toggle.
                checked: pane.showingOriginal || pane.audio.impulseEnabled
                enabled: !pane.audio.effectPending && (pane.audio.impulseEnabled || !!pane.selectedFile?.available)
                onToggled: {
                    if (checked)
                        pane.audio.selectImpulseResponse(pane.selectedFile.path, true);
                    else
                        pane.audio.impulseEnabled = false;
                }
            }
        }
    }
    Rectangle {
        visible: !pane.audio.engineActive && (!pane.selectedFile || pane.selectedFile.has_ir)
        Layout.fillWidth: true
        Layout.leftMargin: 10
        Layout.rightMargin: 10
        implicitHeight: mixContent.implicitHeight + 17
        radius: Theme.cardRadius
        color: Theme.floating.mutedSurface
        ColumnLayout {
            id: mixContent
            x: 10
            y: 9
            width: parent.width - 20
            spacing: 5
            RowLayout {
                Layout.fillHeight: false
                spacing: 5
                Layout.fillWidth: true
                Label {
                    text: qsTr("音效强度")
                    font: Theme.font(11, Theme.boldWeight)
                    color: Theme.floating.text
                }
                Item {
                    Layout.fillWidth: true
                }
                Label {
                    text: pane.showingOriginal ? qsTr("选择音效后可调节") : !pane.audio.impulseEnabled ? qsTr("启用音效后可调节") : pane.audio.impulseMixMode === "reverb" ? qsTr("保留原声，调节混响叠加量") : qsTr("原声与当前音效的混合比例")
                    font: Theme.font(9, Theme.regularWeight)
                    color: Theme.floating.secondaryText
                }
            }
            EchoSelect {
                objectName: "impulseMixMode"
                Layout.fillWidth: true
                colors: Theme.floating
                size: EchoControlSize.Compact
                options: [
                    {
                        value: "blend",
                        label: qsTr("原声 / 音效混合")
                    },
                    {
                        value: "reverb",
                        label: qsTr("叠加混响")
                    }
                ]
                value: pane.audio.impulseMixMode
                enabled: pane.audio.impulseEnabled
                Accessible.name: qsTr("卷积混合方式")
                onValueEdited: nextValue => pane.audio.impulseMixMode = nextValue
            }
            EchoSlider {
                Layout.fillWidth: true
                colors: Theme.floating
                showValue: true
                valueSuffix: "%"
                from: 0
                to: 100
                stepSize: 1
                value: pane.audio.impulseMix * 100
                enabled: pane.audio.impulseEnabled
                Accessible.name: qsTr("音效强度")
                onMoved: pane.audio.impulseMix = value / 100
            }
            RowLayout {
                Layout.fillHeight: false
                spacing: 5
                Layout.fillWidth: true
                Label {
                    text: pane.audio.impulseMixMode === "reverb" ? qsTr("无混响") : qsTr("原声")
                    font: Theme.font(9, Theme.semiboldWeight)
                    color: Theme.floating.secondaryText
                }
                Item {
                    Layout.fillWidth: true
                }
                Label {
                    text: pane.audio.impulseMixMode === "reverb" ? qsTr("最大混响") : qsTr("完整音效")
                    font: Theme.font(9, Theme.semiboldWeight)
                    color: Theme.floating.secondaryText
                }
            }
        }
    }
    Item {
        Layout.fillWidth: true
        Layout.leftMargin: 10
        Layout.rightMargin: 10
        implicitHeight: 34
        EchoDivider {
            anchors.bottom: parent.bottom
            width: parent.width
            lineColor: Theme.floating.controlBorder
        }
        RowLayout {
            width: parent.width
            spacing: 0
            Repeater {
                model: pane.sourceLabels
                delegate: EchoActionButton {
                    id: sourceButton
                    required property int index
                    required property string modelData
                    readonly property bool containsActive: pane.myLibraryContainsActive && pane.selectedFile.source === pane.sources[index]
                    objectName: "myEffectSource-" + index
                    Layout.preferredWidth: 0
                    Layout.fillWidth: true
                    Layout.preferredHeight: 34
                    padding: 0
                    text: modelData
                    hoverEnabled: true
                    contentItem: Item {
                        EchoCountLabel {
                            id: sourceText
                            objectName: "myEffectSourceLabel-" + sourceButton.index
                            badgeName: "myEffectSourceCount-" + sourceButton.index
                            count: pane.audio.impulseResponses.filter(file => file.source === pane.sources[sourceButton.index]).length
                            anchors.centerIn: parent
                            anchors.horizontalCenterOffset: centerOffset(parent.width - width)
                            // Keep the halo clear of the label even before an effect is applied.
                            availableWidth: parent.width - sourceDot.width - sourceDot.haloWidth - sourceDot.anchors.rightMargin
                            width: Math.min(implicitWidth, availableWidth)
                            text: sourceButton.text
                            font: Theme.font(11, Theme.semiboldWeight)
                            lineHeight: 20
                            color: pane.sourceTab === sourceButton.index || sourceButton.hovered || sourceButton.containsActive ? Theme.floating.accentText : Theme.floating.secondaryText
                        }
                        EchoStatusDot {
                            id: sourceDot
                            objectName: "myEffectSourceCurrentDot"
                            visible: sourceButton.containsActive
                            anchors.right: sourceText.left
                            anchors.rightMargin: 6
                            anchors.verticalCenter: sourceText.verticalCenter
                            color: Theme.floating.accent
                            accessibleName: qsTr("当前音效位于%1").arg(sourceButton.text)
                        }
                    }
                    background: Item {
                        Rectangle {
                            anchors.bottom: parent.bottom
                            width: parent.width
                            height: 2
                            color: pane.sourceTab === sourceButton.index ? Theme.floating.accent : "transparent"
                        }
                    }
                    onClicked: {
                        pane.sourcePicked(index);
                    }
                }
            }
        }
    }
    PlaybackArtistEffectSwitch {
        audio: pane.audio
        visible: pane.sources[pane.sourceTab] === "artist"
        Layout.fillWidth: true
        Layout.leftMargin: 14
        Layout.rightMargin: 14
    }
    Item {
        Layout.fillWidth: true
        Layout.fillHeight: true
        GridView {
            id: localEffects
            objectName: "myEffectGrid"
            readonly property font presetFont: Theme.font(12, Theme.semiboldWeight)
            readonly property real presetLineHeight: presetFont.pixelSize * 1.25
            readonly property real presetHeight: Math.max(42, 2 * presetLineHeight + 16)
            anchors.fill: parent
            topMargin: 8
            leftMargin: 8
            rightMargin: 8
            cellWidth: (width - 16) / 3
            cellHeight: presetHeight + 8
            model: pane.surface.visible && visible ? pane.files : null
            reuseItems: true
            EchoViewPoolGuard {
                targetView: localEffects
            }
            clip: true
            cacheBuffer: cellHeight * 3
            delegate: PlaybackEffectPresetButton {
                required property int index
                required property var modelData
                objectName: "myEffectPreset-" + index
                width: localEffects.cellWidth - 8
                height: localEffects.presetHeight
                minimumHeight: 42
                font: localEffects.presetFont
                text: modelData.name
                enabled: modelData.available && !pane.audio.effectPending
                accent: pane.audio.impulseEnabled && pane.audio.impulseResponse === modelData.path
                onClicked: pane.audio.selectImpulseResponse(modelData.path, true)
            }
            ScrollBar.vertical: EchoPopupScrollBar {
                surface: pane.surface
                view: localEffects
                resourceActive: pane.surface.visible && localEffects.visible
            }
        }
        Column {
            x: 16
            y: 32
            width: parent.width - 32
            spacing: 7
            visible: localEffects.count === 0
            Label {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                text: pane.sourceTab === 0 ? qsTr("暂无本地导入音效") : qsTr("此分类暂无已下载音效")
                font: Theme.font(12, Theme.regularWeight)
                color: Theme.floating.secondaryText
            }
            Label {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                text: pane.sourceTab === 0 ? qsTr("在「设置 → 音效管理」中导入音效文件") : qsTr("前往音效广场，找到喜欢的音效")
                font: Theme.font(10, Theme.regularWeight)
                color: Theme.floating.secondaryText
            }
            EchoSoftButton {
                anchors.horizontalCenter: parent.horizontalCenter
                visible: pane.sourceTab !== 0
                text: qsTr("去音效广场")
                implicitHeight: 28
                colors: Theme.floating
                font: Theme.font(11, Theme.regularWeight)
                onClicked: pane.plazaRequested(pane.sources[pane.sourceTab])
            }
        }
    }
}
