pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls.Basic
import EchoMusic.Theme
import EchoMusic.Controls
import EchoMusic.Playback

EchoAnchoredPopup {
    id: popup
    objectName: "playbackEffectPopup"
    required property PlaybackService playback
    readonly property PlaybackAudioControls audio: playback.audioControls
    readonly property AudioEffectCatalog catalog: playback.effectCatalog
    property int tab: 0
    property int librarySourceTab: Math.max(0, ["local", "artist", "headphone", "market"].indexOf((audio.impulseResponses.find(file => file.path === audio.manualImpulseResponse) || {}).source || "local"))
    preferredWidth: 540
    maximumHeight: 460
    padding: 0
    showArrow: false
    sideOffset: 8
    preferAbove: true
    alignEnd: false
    contentItem: Item {
        implicitHeight: 460
        clip: true
        Item {
            id: sidebar
            objectName: "effectSidebar"
            TextMetrics {
                id: tabMetrics
                text: qsTr("音效引擎")
                font: Theme.font(13, Theme.semiboldWeight)
            }
            width: Math.max(88, Math.ceil(tabMetrics.advanceWidth) + 34)
            height: parent.height
            EchoDivider {
                anchors.right: parent.right
                height: parent.height
                orientation: Qt.Vertical
                lineColor: Theme.floating.subtleBorder
            }
            Column {
                x: 6
                y: 12
                width: sidebar.width - 12
                spacing: 4
                Repeater {
                    model: [qsTr("歌曲音效"), qsTr("均衡器"), qsTr("音效引擎"), qsTr("我的音效"), qsTr("音效广场")]
                    delegate: EchoActionButton {
                        id: tabButton
                        required property string modelData
                        required property int index
                        objectName: "effectTab-" + index
                        width: sidebar.width - 12
                        height: 32
                        text: modelData
                        font: Theme.font(13, Theme.semiboldWeight)
                        hoverEnabled: true
                        padding: 0
                        Accessible.role: Accessible.PageTab
                        Accessible.selected: popup.tab === index
                        contentItem: Item {
                            EchoTextTagRow {
                                anchors.centerIn: parent
                                text: tabButton.text
                                font: tabButton.font
                                lineHeight: 20
                                color: popup.tab === tabButton.index ? Theme.accentForeground : tabButton.hovered ? Theme.floating.text : Theme.floating.secondaryText
                            }
                            EchoStatusDot {
                                objectName: "effectSidebarCurrentDot"
                                visible: tabButton.index === 2 ? popup.audio.providerEffectActive : tabButton.index === 3 && popup.audio.impulseEnabled
                                anchors.right: parent.right
                                anchors.rightMargin: 4
                                anchors.verticalCenter: parent.verticalCenter
                                width: 5
                                height: 5
                                color: popup.tab === tabButton.index ? "white" : Theme.floating.accent
                                haloColor: Theme.withAlpha(color, popup.tab === tabButton.index ? 0.18 : 0.14)
                            }
                        }
                        background: Rectangle {
                            radius: Theme.itemRadius
                            color: popup.tab === tabButton.index ? Theme.floating.accent : tabButton.hovered ? Theme.floating.hover : "transparent"
                            EchoDashedFrame {
                                anchors.fill: parent
                                solid: true
                                strokeColor: Theme.floating.accent
                                radius: Theme.itemRadius
                                thickness: 2
                                visible: tabButton.visualFocus
                            }
                        }
                        onClicked: {
                            popup.tab = index;
                        }
                    }
                }
            }
        }
        Item {
            id: pageHost
            objectName: "effectPaneHost"
            x: sidebar.width
            width: parent.width - sidebar.width
            height: parent.height
            Item {
                id: heading
                width: parent.width
                height: 48
                visible: popup.tab !== 4 && !((enginePage.item as PlaybackEnginePane)?.editing ?? false)
                EchoTextTagRow {
                    x: 16
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.alignWhenCentered: false
                    objectName: "playbackEffectHeading"
                    text: popup.tab === 0 ? qsTr("歌曲音效") : popup.tab === 1 ? qsTr("自定义调节") : popup.tab === 2 ? qsTr("音效引擎") : qsTr("我的音效")
                    font: Theme.font(14, Theme.boldWeight)
                    lineHeight: 21
                    color: Theme.floating.text
                }
                Loader {
                    id: enginePickerHost
                    readonly property PlaybackAudioControls audio: popup.audio
                    active: popup.tab === 2 && enginePickerHost.audio.providers.count > 0
                    anchors.right: parent.right
                    anchors.rightMargin: 10
                    anchors.verticalCenter: parent.verticalCenter
                    width: Math.max(0, Math.min(200, parent.width - 100))
                    sourceComponent: EchoSelect {
                        objectName: "effectEnginePicker"
                        size: EchoControlSize.Compact
                        colors: Theme.floating
                        Accessible.name: qsTr("切换音效引擎")
                        enabled: !enginePickerHost.audio.effectPending && !enginePickerHost.audio.providers.busy
                        options: enginePickerHost.audio.providers.options
                        value: enginePickerHost.audio.selectedProviderId
                        onValueEdited: id => {
                            if (id.length && (id !== enginePickerHost.audio.selectedProviderId || !enginePickerHost.audio.engineActive))
                                enginePickerHost.audio.activateProvider(id);
                            // Selection follows the engine acknowledgement, including rejection.
                            syncValue();
                        }
                    }
                }
                EchoButton {
                    size: EchoControlSize.Compact
                    accent: false
                    colors: Theme.floating
                    anchors.right: parent.right
                    anchors.rightMargin: 16
                    anchors.verticalCenter: parent.verticalCenter
                    implicitHeight: 32
                    enabled: !popup.audio.engineActive
                    visible: popup.tab === 1
                    text: qsTr("重置")
                    onClicked: popup.audio.resetEqualizer()
                }
            }
            Loader {
                y: 48
                width: parent.width
                height: parent.height - y
                active: popup.tab === 0
                sourceComponent: PlaybackSongEffectPane {
                    objectName: "effectSongPane"
                    playback: popup.playback
                    surface: popup
                }
            }
            Loader {
                y: 48
                width: parent.width
                height: parent.height - y
                active: popup.tab === 1
                sourceComponent: PlaybackEqualizerPane {
                    objectName: "effectEqualizerPane"
                    audio: popup.audio
                }
            }
            Loader {
                id: enginePage
                y: 48
                width: parent.width
                height: parent.height - y
                active: popup.tab === 2
                sourceComponent: PlaybackEnginePane {
                    objectName: "effectEnginePane"
                    audio: popup.audio
                    editorHost: pageHost
                    uiScale: popup.uiScale
                }
            }
            Loader {
                y: 48
                width: parent.width
                height: parent.height - y
                active: popup.tab === 3
                sourceComponent: PlaybackImpulseEffectPane {
                    objectName: "effectMyEffectsPane"
                    audio: popup.audio
                    surface: popup
                    sourceTab: popup.librarySourceTab
                    onSourcePicked: index => popup.librarySourceTab = index
                    onPlazaRequested: source => {
                        popup.catalog.selectCategory(source);
                        popup.tab = 4;
                    }
                }
            }
            Loader {
                anchors.fill: parent
                active: popup.tab === 4
                sourceComponent: PlaybackEffectPlaza {
                    audio: popup.audio
                    resourceActive: popup.visible
                    catalog: popup.catalog
                    surface: popup
                }
            }
            Label {
                anchors.bottom: parent.bottom
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.margins: 12
                visible: popup.tab === 1 && popup.audio.errorMessage.length > 0
                text: popup.audio.errorMessage
                color: Theme.floating.dangerText
                font: Theme.font(11, Theme.regularWeight)
                wrapMode: Text.Wrap
            }
        }
    }
}
