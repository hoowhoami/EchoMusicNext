pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Shapes
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Playback

GridView {
    id: panel
    readonly property bool editing: controlDialog.visible
    required property PlaybackAudioControls audio
    property real uiScale: 1
    property Item editorHost: panel
    readonly property font presetFont: Theme.font(12, Theme.semiboldWeight)
    readonly property real presetHeight: Math.max(38, 2 * presetFont.pixelSize * 1.25 + 16)
    readonly property real presetGap: 7
    clip: true
    objectName: "dspPresetGrid"
    leftMargin: 10
    rightMargin: 10
    // The final cell already includes a trailing row gap; retain the outer padding.
    bottomMargin: 12 - presetGap
    cellWidth: (width - 20) / 2
    cellHeight: presetHeight + presetGap
    // Slot zero is a host action, never a provider preset ID or payload.
    readonly property var presets: audio.providerPresets
    model: visible && audio.providerId.length ? presets.length + 1 : 0
    reuseItems: true
    EchoViewPoolGuard {
        targetView: panel
    }
    cacheBuffer: cellHeight * 3
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: EchoScrollBar {}
    header: ColumnLayout {
        id: body
        // Keep the full header visible as the resource tags finish laying out.
        onHeightChanged: {
            if (!panel.moving && panel.contentY <= 0)
                Qt.callLater(panel.positionViewAtBeginning);
        }
        width: panel.width - 20
        spacing: 14
        Rectangle {
            objectName: "dspProviderEngineCard"
            Layout.fillWidth: true
            implicitHeight: engineInfo.implicitHeight + 24
            radius: Theme.cardRadius
            color: "transparent"
            Shape {
                anchors.fill: parent
                ShapePath {
                    strokeWidth: 0
                    fillGradient: LinearGradient {
                        x1: 0
                        y1: 0
                        x2: engineInfo.width + 24
                        y2: engineInfo.implicitHeight + 24
                        GradientStop {
                            position: 0
                            color: Theme.withAlpha(Theme.floating.accent, 0.11)
                        }
                        GradientStop {
                            position: 1
                            color: Theme.withAlpha(Theme.floating.accent, 0.03)
                        }
                    }
                    PathRectangle {
                        width: engineInfo.width + 24
                        height: engineInfo.implicitHeight + 24
                        radius: Theme.cardRadius
                    }
                }
            }
            ColumnLayout {
                id: engineInfo
                x: 12
                y: 12
                width: parent.width - 24
                spacing: 12
                RowLayout {
                    Layout.fillHeight: false
                    Layout.fillWidth: true
                    spacing: 6
                    EchoTextTagRow {
                        objectName: "dspProviderNameRow"
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        text: panel.audio.providerName
                        font: Theme.font(13, Theme.boldWeight)
                        lineHeight: 20
                        color: Theme.floating.text
                        textTagSpacing: 6
                        EchoTextTagRow {
                            objectName: "dspProviderVersion"
                            text: "v" + (panel.audio.providerInfo.version || "")
                            font: Theme.font(9, Theme.semiboldWeight)
                            lineHeight: 20
                            color: Theme.floating.secondaryText
                        }
                    }
                    RowLayout {
                        Layout.fillHeight: false
                        objectName: "dspProviderStatusRow"
                        Layout.fillWidth: false
                        Layout.minimumWidth: implicitWidth
                        Layout.maximumWidth: implicitWidth
                        spacing: 5
                        Rectangle {
                            Layout.preferredWidth: 6
                            Layout.minimumWidth: 6
                            Layout.maximumWidth: 6
                            Layout.preferredHeight: 6
                            Layout.minimumHeight: 6
                            Layout.maximumHeight: 6
                            radius: 3
                            color: panel.audio.engineActive ? "#22a06b" : Theme.floating.secondaryText
                        }
                        EchoTextTagRow {
                            objectName: "dspProviderStatusText"
                            text: panel.audio.effectPending ? qsTr("加载中") : !panel.audio.engineActive ? qsTr("已关闭") : panel.audio.graph.provider_id ? qsTr("运行中") : qsTr("已就绪")
                            font: Theme.font(9, Theme.boldWeight)
                            lineHeight: 20
                            color: panel.audio.engineActive ? "#22a06b" : Theme.floating.secondaryText
                        }
                    }
                }
                RowLayout {
                    Layout.fillHeight: false
                    spacing: 5
                    Layout.fillWidth: true
                    EchoTextTagRow {
                        Layout.fillWidth: true
                        text: qsTr("输出设备")
                        font: Theme.font(10, Theme.boldWeight)
                        lineHeight: 20
                        color: Theme.floating.secondaryText
                    }
                    EchoTabBar {
                        objectName: "dspOutputDeviceTabs"
                        Layout.fillWidth: false
                        Layout.preferredWidth: 160
                        Layout.minimumWidth: 160
                        Layout.maximumWidth: 160
                        Layout.fillHeight: false
                        implicitWidth: 160
                        compact: true
                        labels: [qsTr("扬声器"), qsTr("耳机")]
                        currentIndex: panel.audio.providerMode === "headphone" ? 1 : 0
                        colors: Theme.floating
                        enabled: !panel.audio.effectPending
                        onPicked: index => panel.audio.setProviderMode(index === 1 ? "headphone" : "speaker")
                    }
                }
                Flow {

                    Layout.fillWidth: true
                    spacing: 5
                    Repeater {
                        model: ((panel.audio.providerInfo.manifest || {}).resources || []).slice(0, 64)
                        delegate: EchoTag {
                            required property var modelData
                            text: modelData.kind === "vpf" ? qsTr("VPF 支持") : modelData.kind === "impulse-response" ? qsTr("脉冲响应") : modelData.kind
                            tone: modelData.kind === "vpf" ? EchoTag.Custom : EchoTag.Muted
                            customTone: "#22a06b"
                            colors: Theme.floating
                        }
                    }
                }
            }
        }
        RowLayout {
            Layout.fillHeight: false
            spacing: 5
            objectName: "dspPresetSectionHeading"
            Layout.fillWidth: true
            Layout.leftMargin: 2
            Layout.rightMargin: 2
            Layout.bottomMargin: 8
            EchoTextTagRow {
                Layout.fillWidth: true
                text: qsTr("引擎预设")
                font: Theme.font(11, Theme.boldWeight)
                lineHeight: 17
                color: Theme.floating.text
            }
            EchoTextTagRow {
                Layout.fillWidth: false
                Layout.maximumWidth: implicitWidth
                text: qsTr("原声由播放器提供")
                font: Theme.font(9, Theme.semiboldWeight)
                lineHeight: 17
                color: Theme.floating.secondaryText
            }
        }
    }
    delegate: Item {
        id: preset
        required property int index
        readonly property bool original: index === 0
        property var presetData: original ? {
            label: qsTr("原声"),
            description: qsTr("关闭引擎预设和文件音效")
        } : panel.presets[index - 1] || {}
        readonly property bool playing: original ? !panel.audio.engineActive && !panel.audio.impulseEnabled : panel.audio.providerEffectActive && panel.audio.providerPresetId === presetData.id
        width: panel.cellWidth
        height: panel.presetHeight
        // GridView owns cell coordinates. Split the sole 7px column gap inside
        // the cells so both outside edges stay flush with the engine card.
        Item {
            id: presetOption
            containmentMask: EchoRoundedHitMask {
                target: presetOption
                radius: Theme.itemRadius
            }
            objectName: preset.original ? "dspOriginalOption" : "dspPresetOption-" + preset.presetData.id
            x: preset.index % 2 * panel.presetGap / 2
            width: preset.width - panel.presetGap / 2
            height: preset.height
            EchoActionBackground {
                anchors.fill: parent
                radius: Theme.itemRadius
                colors: Theme.floating
                accent: preset.playing
                highlighted: presetHover.hovered
                pressed: presetButton.down
            }
            HoverHandler {
                id: presetHover
            }
            EchoActionButton {
                id: presetButton
                containmentMask: EchoRoundedHitMask {
                    target: presetButton
                    radius: Theme.itemRadius
                    bounds: Qt.rect(0, 0, presetOption.width, presetOption.height)
                }
                objectName: preset.original ? "dspOriginalButton" : "dspPresetButton-" + preset.presetData.id
                anchors.left: parent.left
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.right: presetSettings.visible ? presetSettings.left : parent.right
                leftPadding: 9
                rightPadding: 9
                topPadding: 8
                bottomPadding: 8
                text: preset.presetData.label
                font: panel.presetFont
                enabled: !panel.audio.effectPending
                opacity: enabled ? 1 : 0.45
                onClicked: {
                    if (preset.original)
                        panel.audio.impulseEnabled = false;
                    else
                        panel.audio.selectProviderPreset(preset.presetData.id);
                }
                Accessible.description: preset.presetData.description || ""
                EchoToolTip {
                    objectName: "dspPresetToolTip"
                    parent: preset
                    text: preset.presetData.label
                    description: preset.presetData.description !== preset.presetData.label ? preset.presetData.description || "" : ""
                    requestedVisible: presetHover.hovered && (description.length > 0 || presetText.truncated)
                }
                contentItem: Item {
                    implicitHeight: presetText.implicitHeight
                    PlaybackEffectName {
                        id: presetText
                        objectName: "dspPresetLabel"
                        anchors.verticalCenter: parent.verticalCenter
                        width: parent.width
                        text: presetButton.text
                        font: presetButton.font
                        color: preset.playing ? Theme.floating.accentText : Theme.floating.text
                        wrapTags: false
                        fillTextWidth: true
                        textTagSpacing: 6
                        EchoTag {
                            objectName: "dspPresetDeviceTag"
                            visible: preset.presetData.recommendedDevice === "headphone"
                            text: qsTr("耳机")
                            tone: EchoTag.Accent
                            colors: Theme.floating
                        }
                    }
                }
                background: Rectangle {
                    color: "transparent"
                    radius: Theme.controlRadius
                    EchoDashedFrame {
                        anchors.fill: parent
                        solid: true
                        strokeColor: Theme.floating.accent
                        radius: Theme.controlRadius
                        thickness: 2
                        visible: presetButton.visualFocus
                    }
                }
            }
            EchoIconButton {
                id: presetSettings
                objectName: preset.original ? "dspOriginalSettings" : "dspPresetSettings-" + preset.presetData.id
                visible: (preset.presetData.controls || []).length > 0
                glyph: "settings"
                text: preset.presetData.label + qsTr("设置")
                colors: Theme.floating
                implicitWidth: 28
                implicitHeight: 28
                anchors.right: parent.right
                anchors.rightMargin: 4
                anchors.verticalCenter: parent.verticalCenter
                padding: 6.5
                enabled: !panel.audio.effectPending
                onClicked: {
                    panel.audio.editProviderPreset(preset.presetData.id);
                    controlDialog.open();
                }
            }
        }
    }
    footer: ColumnLayout {
        width: panel.width - 20
        spacing: 14
        Label {
            id: emptyPresets
            visible: panel.audio.providerPresets.length === 0
            Layout.fillWidth: true
            text: qsTr("当前引擎没有声明额外预设。")
            padding: 12
            horizontalAlignment: Text.AlignHCenter
            color: Theme.floating.secondaryText
            font: Theme.font(10, Theme.semiboldWeight)
            // The pixel-snapped frame keeps the dashed outline stable
            // while the window resizes; a Shape path re-tessellates
            // every frame and visibly jittered here.
            background: EchoDashedFrame {
                strokeColor: Theme.floating.controlBorder
                radius: Theme.controlRadius
                dashLength: 4
            }
        }
        Label {
            Layout.fillWidth: true
            visible: text.length > 0
            text: panel.audio.errorMessage
            font: Theme.font(12, Theme.regularWeight)
            color: Theme.floating.dangerText
            wrapMode: Text.Wrap
        }
    }
    Rectangle {
        id: controlDialog
        objectName: "dspPresetControlsPanel"
        parent: panel.editorHost === panel ? panel : panel.editorHost.parent
        x: panel.editorHost === panel ? 0 : panel.editorHost.x
        y: panel.editorHost === panel ? 0 : panel.editorHost.y
        width: panel.editorHost.width
        height: panel.editorHost.height
        z: 4
        visible: false
        color: "transparent"
        Shape {
            anchors.fill: parent
            ShapePath {
                strokeWidth: 0
                fillColor: Theme.floating.elevated
                PathRectangle {
                    width: controlDialog.width
                    height: controlDialog.height
                    topLeftRadius: 0
                    bottomLeftRadius: 0
                    topRightRadius: Theme.popoverRadius
                    bottomRightRadius: Theme.popoverRadius
                }
            }
        }
        property string heading: panel.audio.providerPresets.filter(p => p.id === panel.audio.providerEditingPreset).map(p => p.label).join("") + qsTr("设置")
        function open(): void {
            visible = true;
            forceActiveFocus();
        }
        function close(): void {
            visible = false;
        }
        Keys.onEscapePressed: event => {
            close();
            event.accepted = true;
        }
        MouseArea {
            anchors.fill: parent
        }
        RowLayout {
            id: editorHeader
            x: 10
            y: 12
            width: parent.width - 20
            spacing: 8
            EchoIconButton {
                objectName: "dspPresetEditorBack"
                Layout.fillWidth: false
                Layout.fillHeight: false
                Layout.minimumWidth: 28
                Layout.maximumWidth: 28
                Layout.minimumHeight: 28
                Layout.maximumHeight: 28
                glyph: "arrow-left"
                text: qsTr("返回引擎预设")
                colors: Theme.floating
                implicitWidth: 28
                implicitHeight: 28
                padding: 5
                onClicked: controlDialog.close()
            }
            ColumnLayout {
                Layout.fillHeight: false
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                spacing: 3
                EchoTextTagRow {
                    Layout.fillWidth: true
                    text: controlDialog.heading
                    font: Theme.font(13, Theme.boldWeight)
                    lineHeight: 20
                    color: Theme.floating.text
                }
                EchoTextTagRow {
                    Layout.fillWidth: true
                    text: panel.audio.providerName + " · " + (panel.audio.providerMode === "headphone" ? qsTr("耳机") : qsTr("扬声器"))
                    font: Theme.font(10, Theme.regularWeight)
                    lineHeight: 15
                    color: Theme.floating.secondaryText
                }
            }
            EchoButton {
                text: qsTr("恢复默认")
                Layout.fillWidth: false
                Layout.fillHeight: false
                Layout.maximumWidth: implicitWidth
                size: EchoControlSize.Compact
                accent: false
                colors: Theme.floating
                enabled: !panel.audio.effectPending
                opacity: 1
                onClicked: panel.audio.resetProviderControls()
            }
        }
        ListView {
            id: controls
            y: editorHeader.y + editorHeader.height + 12
            width: parent.width
            height: parent.height - y
            reuseItems: true
            EchoViewPoolGuard {
                targetView: controls
            }
            clip: true
            // Manifest rows keep their order, including conditional controls.
            // Replacing a QVariantList model on each edit resets delegates and scrolling.
            readonly property var rows: controlDialog.visible ? panel.audio.providerControls : []
            model: rows.length
            leftMargin: 14
            rightMargin: 14
            bottomMargin: 14
            spacing: 7
            ScrollBar.vertical: EchoScrollBar {}
            header: !panel.audio.providerEffectActive || panel.audio.providerEditingPreset !== panel.audio.providerPresetId ? savedNote : null
            Component {
                id: savedNote
                Label {
                    width: controls.width - 28
                    topPadding: 6
                    bottomPadding: 12
                    text: qsTr("参数自动保存，选用此音效时生效")
                    font: Theme.font(11, Theme.regularWeight)
                    color: Theme.floating.secondaryText
                    wrapMode: Text.Wrap
                }
            }
            delegate: DspProviderControlCard {
                required property int index
                // Pooled delegates can outlive their row when the editor closes.
                modelData: controls.rows[index] ?? ({
                        id: "",
                        label: "",
                        shown: false
                    })
                width: controls.width - 28
                height: implicitHeight
                audio: panel.audio
            }
        }
    }
    onVisibleChanged: if (!visible) {
        controlDialog.close();
    }
    Connections {
        target: panel.audio
        function onChanged() {
            if (!panel.audio.providerEditingPreset.length)
                controlDialog.close();
        }
    }
    Component.onDestruction: {
        controlDialog.close();
    }
}
