pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Theme
import EchoMusic.Controls
import EchoMusic.Playback

EchoActionButton {
    id: card
    required property string entryKey
    required property string title
    required property bool selected
    required property url preview
    required property bool hasSettings
    signal settingsRequested
    signal chosen
    objectName: entryKey === "cover" ? "coverLyricSkinCard" : entryKey === "portrait" ? "portraitLyricSkinCard" : entryKey === "lyric" ? "simpleLyricSkinCard" : entryKey === "fullCover" ? "fullCoverLyricSkinCard" : entryKey === "ktv" ? "ktvLyricSkinCard" : entryKey === "photoWall" ? "photoWallLyricSkinCard" : "pluginLyricSkinCard"
    implicitHeight: (width - leftPadding - rightPadding) * 9 / 16 + topPadding + bottomPadding + content.spacing + EchoControlSize.heightFor(EchoControlSize.Small)
    padding: 11
    bottomPadding: 6
    hoverEnabled: true
    Accessible.name: card.title
    Accessible.checked: card.selected
    onClicked: card.chosen()
    background: Rectangle {
        radius: Theme.cardRadius
        color: card.hovered && !settingsButton.hovered ? Theme.floating.hover : Theme.floatingCard
        EchoDashedFrame {
            anchors.fill: parent
            solid: true
            strokeColor: card.selected || card.visualFocus ? Theme.accent : Theme.floatingBorder
            thickness: card.visualFocus ? 2 : 1
            radius: Theme.cardRadius
        }
    }
    contentItem: ColumnLayout {
        id: content
        spacing: 4
        Rectangle {
            objectName: "coverSkinPreview"
            Layout.fillWidth: true
            Layout.fillHeight: true
            radius: Theme.controlRadius
            gradient: Gradient {
                orientation: Gradient.Horizontal
                GradientStop {
                    position: 0
                    color: card && card.entryKey === "fullCover" ? "#bf5838" : "#1b1f27"
                }
                GradientStop {
                    position: 1
                    color: "#101216"
                }
            }
            Rectangle {
                visible: card && card.entryKey !== "ktv" && card.entryKey !== "photoWall" && card.entryKey !== "fullCover" && card.entryKey !== "portrait" && card.entryKey !== "lyric"
                x: 12
                y: (parent.height - height) / 2
                width: 34
                height: width
                radius: Theme.mediaRadius
                gradient: Gradient {
                    GradientStop {
                        position: 0
                        color: "#5b8def"
                    }
                    GradientStop {
                        position: .55
                        color: "#8b5cf6"
                    }
                    GradientStop {
                        position: 1
                        color: "#ec4899"
                    }
                }
            }
            Loader {
                anchors.fill: parent
                active: card && card.entryKey === "ktv"
                sourceComponent: Rectangle {
                    radius: Theme.controlRadius
                    gradient: Gradient {
                        GradientStop {
                            position: 0
                            color: "#322047"
                        }
                        GradientStop {
                            position: .38
                            color: "#925079"
                        }
                        GradientStop {
                            position: 1
                            color: "#101327"
                        }
                    }
                    EchoIcon {
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: parent.height * .15
                        width: 22
                        height: 22
                        name: "microphone"
                        color: "#eddbfb"
                    }
                    Column {
                        anchors.bottom: parent.bottom
                        anchors.bottomMargin: 10
                        anchors.horizontalCenter: parent.horizontalCenter
                        spacing: 5
                        Rectangle {
                            width: 84
                            height: 5
                            radius: 2
                            color: "#83ffffff"
                            Rectangle {
                                width: 51
                                height: parent.height
                                radius: 2
                                color: "white"
                            }
                        }
                        Rectangle {
                            anchors.horizontalCenter: parent.horizontalCenter
                            width: 58
                            height: 3
                            radius: 1
                            color: "#70ffffff"
                        }
                    }
                }
            }
            Loader {
                anchors.fill: parent
                anchors.margins: 5
                active: card && card.entryKey === "photoWall"
                sourceComponent: Item {
                    id: sample
                    objectName: "photoWallSkinPreview"
                    clip: true
                    readonly property list<color> swatches: ["#493d58", "#506a83", "#397d87", "#ab605e", "#aa9562", "#6a769a", "#706485", "#a75542", "#eabb80", "#21617c", "#945956", "#688471", "#c19f81"]
                    PhotoWallLayout {
                        id: mini
                        viewport: Qt.size(1200, 800)
                        quality: 0
                        songs: sample.swatches.length
                        Component.onCompleted: advance(0)
                    }
                    Repeater {
                        model: mini
                        Rectangle {
                            required property int song
                            required property rect bounds
                            // The model publishes card-local bounds. Map them back to
                            // the preview viewport before fitting its aspect ratio.
                            readonly property rect frame: mini.cardTransform.mapRect(bounds)
                            width: Math.max(0, frame.width * sample.width / mini.viewport.width - 1)
                            height: Math.max(0, frame.height * sample.height / mini.viewport.height - 1)
                            x: frame.x * sample.width / mini.viewport.width
                            y: frame.y * sample.height / mini.viewport.height
                            radius: Theme.microRadius
                            color: sample.swatches[song]
                        }
                    }
                    Column {
                        x: sample.width * .32
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 4
                        Repeater {
                            model: [.2, .29, .23]
                            Rectangle {
                                required property real modelData
                                width: sample.width * modelData
                                height: modelData === .29 ? 4 : 3
                                color: Theme.withAlpha("white", modelData === .29 ? .96 : .46)
                            }
                        }
                    }
                }
            }
            Column {
                visible: card && card.entryKey !== "ktv" && card.entryKey !== "photoWall"
                x: card && (card.entryKey === "portrait" || card.entryKey === "lyric") ? 16 : card && card.entryKey === "fullCover" ? parent.width * .52 : 56
                y: card && card.entryKey === "portrait" ? parent.height - height - 12 : (parent.height - height) / 2
                width: parent.width - x - (x === 16 ? 16 : 12)
                spacing: 5
                Repeater {
                    model: card && card.entryKey === "lyric" ? [.5, .78, .6, .4] : [.8, .55, .65]
                    Rectangle {
                        required property real modelData
                        width: parent ? parent.width * modelData : 0
                        anchors.horizontalCenter: card && (card.entryKey === "portrait" || card.entryKey === "lyric") ? parent.horizontalCenter : undefined
                        height: card && card.entryKey === "lyric" && modelData === .78 ? 6 : 4
                        radius: Theme.microRadius
                        color: Theme.withAlpha("white", card && card.entryKey === "lyric" ? modelData === .78 ? .9 : .18 : modelData === .55 ? .4 : .22)
                    }
                }
            }
            EchoCover {
                anchors.fill: parent
                visible: card.preview.toString().length > 0
                source: card.preview
                resourceActive: card.visible
                cornerRadius: Theme.controlRadius
            }
            EchoSelectionBadge {
                objectName: "coverSkinSelectionBadge"
                z: 2
                visible: card.selected
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: 8
            }
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 4
            EchoTextLine {
                id: skinTitle
                objectName: "lyricSkinCardTitle"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: card.title
                font: Theme.font(13, Theme.semiboldWeight)
                lineHeight: EchoControlSize.heightFor(EchoControlSize.Small)
                color: Theme.floatingText
                fillTextWidth: true
                stableElisionBaseline: true
                HoverHandler {
                    id: titleHover
                    enabled: skinTitle.isTruncated()
                    cursorShape: Qt.PointingHandCursor
                }
                EchoToolTip {
                    objectName: "lyricSkinTitleTip"
                    parent: skinTitle
                    requestedVisible: titleHover.hovered && titleHover.enabled
                    text: skinTitle.text
                }
            }
            EchoIconButton {
                id: settingsButton
                objectName: "lyricSkinCardSettings"
                visible: card.hasSettings
                visualContentActive: visible
                implicitWidth: EchoControlSize.heightFor(EchoControlSize.Small)
                Layout.minimumWidth: implicitWidth
                implicitHeight: implicitWidth
                padding: 6
                colors: Theme.floating
                glyph: "settings"
                text: qsTr("%1设置").arg(card.title)
                onClicked: card.settingsRequested()
            }
        }
    }
}
