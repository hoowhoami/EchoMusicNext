pragma ComponentBehavior: Bound
import QtQuick
import EchoMusic.Controls
import EchoMusic.Theme

// Fixed decorative theme miniature. Ratio geometry stays outside layout size
// hints to avoid size feedback through nested layouts.
Rectangle {
    id: preview
    objectName: "themeThumbnail"
    required property bool solid
    required property color seed
    property string builtinKey: ""
    property bool glassTheme: false
    property bool resourceActive: true
    property var paletteOverride: ({})
    readonly property var previewColors: Object.assign({}, Theme.store.previewPalette(Theme.dark, seed, solid), paletteOverride, paletteOverride.secondaryText !== undefined ? {
        secondary: paletteOverride.secondaryText
    } : {})
    implicitHeight: width / 1.6
    color: previewColors.shell
    radius: 10
    clip: true
    Loader {
        anchors.fill: parent
        active: preview.visible && preview.resourceActive && preview.builtinKey === "custom"
        sourceComponent: artwork
    }
    Component {
        id: artwork
        Item {
            Image {
                id: picture
                anchors.fill: parent
                source: Theme.store.backgroundImage
                sourceSize.width: Math.ceil(preview.width * Screen.devicePixelRatio)
                fillMode: Image.PreserveAspectCrop
                asynchronous: true
                cache: false
                opacity: 0.62
            }
            EchoIcon {
                anchors.centerIn: parent
                width: 32
                height: 32
                name: "photo"
                color: preview.previewColors.secondary
                visible: picture.status !== Image.Ready
            }
        }
    }
    Item {
        id: sidebar
        visible: preview.builtinKey !== "custom"
        x: preview.width * 0.08
        y: preview.height * 0.16
        width: preview.width * 0.13
        height: preview.height * 0.68
        Rectangle {
            width: sidebar.width * 0.75
            height: width
            radius: width / 2
            color: preview.previewColors.secondary
            opacity: 0.17
        }
        Repeater {
            model: 4
            delegate: Rectangle {
                required property int index
                y: sidebar.height * (0.38 + index * 0.18)
                width: sidebar.width * (index % 2 ? 0.7 : 1)
                height: sidebar.height * 0.05
                radius: height / 2
                color: preview.previewColors.text
                opacity: index === 0 ? 0.45 : 0.2
            }
        }
    }

    Rectangle {
        objectName: "themeThumbnailSidebarDivider"
        visible: preview.builtinKey !== "custom"
        x: main.x - 4
        y: 12
        width: .5
        height: preview.height - 24
        color: preview.previewColors.secondary
        opacity: .2
    }

    Rectangle {
        id: main
        visible: preview.builtinKey !== "custom"
        x: 12 + (preview.width - 24) * 0.23 + 6
        y: 12
        width: preview.width - x - 12
        height: preview.height - player.height - 30
        color: "transparent"
        radius: 0
        clip: true
        Rectangle {
            x: 9
            y: 9
            width: (main.width - 18) * 0.6
            height: 7
            radius: 4
            color: preview.previewColors.secondary
            opacity: 0.13
        }
        Rectangle {
            x: 9
            y: 22
            width: (main.width - 18) * 0.35
            height: 4
            radius: 2
            color: preview.previewColors.text
            opacity: 0.72
        }
        Repeater {
            model: 3
            delegate: Rectangle {
                required property int index
                readonly property real cell: (main.width - 28) / 3
                x: 9 + index * (cell + 5)
                y: 32
                width: cell
                height: Math.max(0, Math.min(cell, main.height - y))
                radius: 4
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop {
                        position: 0
                        color: preview.previewColors.accent
                    }
                    GradientStop {
                        position: 1
                        color: preview.previewColors.main
                    }
                }
            }
        }
    }

    Rectangle {
        id: player
        objectName: "themeThumbnailPlayer"
        x: main.x
        y: main.y + main.height + 6
        width: main.width
        height: width * 64 / 360
        color: preview.previewColors.player
        radius: preview.glassTheme ? height / 2 : 6
        EchoLiquidGlass {
            anchors.fill: parent
            source: null
            ambient: true
            interactive: false
            visible: preview.glassTheme && preview.resourceActive
            radius: parent.radius
            tint: Theme.withAlpha(preview.previewColors.accent, .08)
            fallbackColor: tint
        }
        Rectangle {
            x: player.height * 0.2
            anchors.verticalCenter: parent.verticalCenter
            width: player.height * 0.6
            height: width
            radius: width * 0.25
            color: preview.previewColors.accent
        }
        Rectangle {
            x: player.height
            anchors.verticalCenter: parent.verticalCenter
            width: player.width - 2 * x
            height: player.height * 0.12
            radius: height / 2
            color: Theme.withAlpha(preview.previewColors.text, 0.12)
            Rectangle {
                width: parent.width * 0.38
                height: parent.height
                radius: parent.radius
                color: preview.previewColors.accent
            }
        }
        EchoIcon {
            anchors.verticalCenter: parent.verticalCenter
            x: player.width - player.height * 0.8
            width: player.height * 0.55
            height: width
            name: "player-play"
            color: preview.previewColors.text
            resourceActive: preview.resourceActive && preview.visible
        }
    }
}
