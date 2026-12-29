pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Templates as T
import QtQuick.Layouts
import EchoMusic.Controls
import EchoMusic.Theme
import EchoMusic.Playback

Rectangle {
    id: group
    required property CastService output
    property string pinTarget: ""
    property real maximumListHeight: 320
    property bool compact: false
    property T.Popup popupSurface: null
    signal connectionRequested
    function connectDevice(target: string, pin: string): void {
        output.connectTarget(target, pin);
        connectionRequested();
    }
    Connections {
        target: group.output
        function onChanged() {
            if (!group.output.enabled || (!group.output.busy && group.output.remote && !group.output.errorMessage.length))
                group.pinTarget = "";
        }
    }
    Component {
        id: connectingState
        EchoButtonContent {
            text: qsTr("连接中")
            loading: true
            spacing: 4
            font: Theme.font(11, Theme.semiboldWeight)
            color: Theme.floating.accentText
        }
    }
    Component {
        id: pairingState
        EchoTag {
            id: pairingTag
            text: qsTr("需验证")
            colors: Theme.floating
            tone: EchoTag.Muted
            contentComponent: EchoButtonContent {
                text: pairingTag.text
                font: pairingTag.font
                color: Theme.floatingSecondaryText
                glyph: "lock"
                glyphSize: 11
                spacing: 4
            }
        }
    }
    implicitHeight: content.implicitHeight + (compact ? 0 : 20)
    color: compact ? "transparent" : Theme.withAlpha(Theme.floating.tone, 0.032)
    border.color: compact ? "transparent" : Theme.floating.controlBorder
    radius: Theme.cardRadius
    ColumnLayout {
        id: content
        x: group.compact ? 0 : 10
        y: group.compact ? 0 : 10
        width: parent.width - x * 2
        spacing: group.compact ? 7 : 8
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: false
            Layout.leftMargin: group.compact ? 2 : 0
            Layout.rightMargin: group.compact ? 2 : 0
            Layout.topMargin: group.compact ? 1 : 0
            EchoTextTagRow {
                text: qsTr("可用设备")
                font: Theme.font(13, 800)
                color: Theme.floatingText
            }
            Item {
                Layout.fillWidth: true
            }
            EchoBadge {
                objectName: "castDeviceCount"
                count: qsTr("%1 台").arg(devices.count)
                font: Theme.font(group.compact ? 11 : 12, Theme.boldWeight)
                colors: Theme.floating
                tone: EchoBadge.Muted
                plain: true
            }
        }
        EchoBoundedListView {
            id: devices
            maximumViewportHeight: group.maximumListHeight
            objectName: group.compact ? "playbackCastDevices" : "settingsCastDevices"
            Layout.fillWidth: true
            minimumViewportHeight: 0
            emptyViewportHeight: emptyState.implicitHeight + (group.compact ? 10 : 18)
            Layout.preferredHeight: implicitHeight
            model: group.output
            clip: true
            reuseItems: true
            spacing: group.compact ? 5 : 8
            boundsBehavior: Flickable.StopAtBounds
            delegate: EchoCardButton {
                id: device
                cornerRadius: Theme.controlRadius
                required property int index
                required property string targetId
                required property string sourceLabel
                required property string sourceColor
                objectName: "castDevice-" + targetId
                required property string deviceTitle
                required property string deviceDetail
                required property bool needsPin
                required property bool deviceAvailable
                required property bool deviceActive
                required property bool deviceConnecting
                width: ListView.view.width
                readonly property bool expanded: group.pinTarget === targetId && needsPin
                height: (group.compact ? 50 : 54) + (expanded ? 39 : 0)
                leftPadding: group.compact ? deviceActive ? 14 : 9 : deviceActive ? 16 : 10
                rightPadding: group.compact ? 9 : 10
                topPadding: group.compact ? 7 : 8
                bottomPadding: topPadding
                enabled: group.output.enabled && deviceAvailable && !group.output.busy
                hoverEnabled: true
                opacity: deviceAvailable ? 1 : 0.5
                Accessible.name: deviceTitle
                Accessible.description: [sourceLabel, deviceDetail].filter(Boolean).join(" · ")
                onClicked: {
                    group.pinTarget = needsPin ? targetId : "";
                    if (!needsPin)
                        group.connectDevice(targetId, "");
                }
                background: Rectangle {
                    radius: device.cornerRadius
                    color: group.compact && device.deviceActive ? Theme.withAlpha(Theme.floating.accent, 0.06) : device.hovered || device.deviceActive || device.deviceConnecting || device.expanded ? Theme.floating.hover : group.compact ? "transparent" : Theme.floating.elevated
                    border.color: device.hovered || device.deviceActive || device.deviceConnecting || device.expanded ? Theme.withAlpha(Theme.floating.accent, group.compact ? 0.20 : 0.24) : "transparent"
                    Rectangle {
                        visible: device.deviceActive
                        x: group.compact ? 4 : 5
                        y: group.compact ? 8 : 10
                        width: 3
                        height: parent.height - y * 2
                        radius: 1.5
                        color: Theme.floating.accent
                    }
                }
                contentItem: ColumnLayout {
                    spacing: 3
                    EchoTextTagRow {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        fillTextWidth: true
                        wrapTags: false
                        text: device.deviceTitle
                        font: Theme.font(12, 650)
                        color: Theme.floatingText
                        Loader {
                            active: device.deviceConnecting || device.needsPin
                            visible: active
                            sourceComponent: device.deviceConnecting ? connectingState : pairingState
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        spacing: 6
                        EchoTag {
                            id: sourceTag
                            objectName: "castSourceTag"
                            colors: Theme.floating
                            tone: device.sourceColor.length ? EchoTag.Custom : EchoTag.Accent
                            customTone: device.sourceColor || Theme.floating.accent
                            borderVisible: false
                            font: Theme.font(10, Theme.boldWeight)
                            text: tagMetrics.displayText
                            EchoTextInkMetrics {
                                id: tagMetrics
                                text: device.sourceLabel
                                font: sourceTag.font
                                layoutWidth: Math.max(0, Math.min(120, device.availableWidth * 0.48) - 10)
                                elide: true
                            }
                        }
                        EchoTextTagRow {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            text: device.deviceDetail
                            font: Theme.font(11, Theme.regularWeight)
                            color: Theme.floatingSecondaryText
                        }
                    }
                    RowLayout {
                        visible: device.expanded
                        Layout.fillWidth: true
                        spacing: 6
                        EchoTextField {
                            id: pin
                            objectName: "castPinInput"
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            size: EchoControlSize.Small
                            maximumLength: 32
                            echoMode: TextInput.Normal
                            colors: Theme.floating
                            placeholderText: qsTr("输入密码/验证码")
                            Accessible.name: placeholderText
                            onAccepted: group.connectDevice(device.targetId, text)
                        }
                        EchoSoftButton {
                            text: qsTr("连接")
                            size: EchoControlSize.Small
                            colors: Theme.floating
                            enabled: !group.output.busy
                            onClicked: group.connectDevice(device.targetId, pin.text)
                        }
                    }
                }
                onExpandedChanged: {
                    pin.clear();
                    if (expanded)
                        Qt.callLater(revealPin);
                }
                function revealPin(): void {
                    if (expanded && index >= 0) {
                        devices.positionViewAtIndex(index, ListView.Contain);
                        pin.forceActiveFocus();
                    }
                }
            }
            Label {
                id: emptyState
                anchors.centerIn: parent
                visible: devices.count === 0
                text: !group.output.enabled ? qsTr("投放未启用") : group.output.searching ? qsTr("正在搜索设备") : qsTr("没有找到设备")
                font: Theme.font(group.compact ? 11 : 12, group.compact ? Theme.semiboldWeight : Theme.strongWeight)
                lineHeightMode: Text.FixedHeight
                lineHeight: group.compact ? 16.5 : 18
                color: Theme.floatingSecondaryText
            }
            ScrollBar.vertical: EchoPopupScrollBar {
                surface: group.popupSurface
                surfaceEdge: group.compact
                view: devices
                resourceActive: group.visible
            }
        }
    }
}
