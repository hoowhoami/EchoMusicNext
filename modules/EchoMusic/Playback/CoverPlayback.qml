pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import EchoMusic.Theme
import EchoMusic.Controls
import EchoMusic.Playback

EchoUiGrid {
    id: body
    partRole: "layout.playback"
    partKey: "cover"
    required property PlaybackService playback
    required property ThemeColors colors
    required property PlaybackPageMotion pageMotion
    required property bool resourceActive
    required property real pageWidth
    required property real pageHeight
    required property real renderTime
    property real controlsTopReserve: 0
    property real overlayRightReserve: 0
    readonly property alias cover: albumCover
    readonly property alias coverSlot: pressure
    readonly property bool narrow: body.pageWidth <= 768
    property bool fullCover: false
    readonly property bool centered: !fullCover && playback.hasTrack && playback.lyricState === "empty" && playback.lyrics.count === 0
    readonly property real lyricReserve: Math.max(96, controlsTopReserve + 16)
    readonly property bool shortBody: centered ? height < 260 : height - lyricReserve < 400
    readonly property real narrowCover: shortBody ? Math.max(48, Math.min(140, centered ? height - 12 : height - lyricReserve - 128)) : 160
    columns: narrow || centered ? 1 : 2
    columnSpacing: 32
    rowSpacing: shortBody ? 6 : 16
    EchoUiColumn {
        id: coverSide
        visible: !body.fullCover
        Layout.alignment: Qt.AlignHCenter | Qt.AlignVCenter
        partRole: "layout.playback"
        partKey: "coverSide"
        objectName: "playbackPageCoverSide"
        Layout.minimumWidth: 0
        Layout.maximumWidth: Layout.preferredWidth
        Layout.preferredWidth: body.narrow ? body.width : Math.max(280, Math.min((body.width + 64) * 0.35, 420))
        Layout.preferredHeight: body.narrow ? body.shortBody ? body.narrowCover + 6 : 260 : -1
        Layout.fillHeight: !body.narrow
        spacing: 0
        Item {
            visible: !body.narrow
            Layout.fillHeight: true
        }
        CoverInteraction {
            id: pressure
            objectName: "playbackCoverInteraction"
            interactive: body.resourceActive && !body.fullCover && !body.pageMotion.coverFlight && body.pageMotion.hostOpacity === 1
            Layout.topMargin: body.narrow ? body.shortBody ? 6 : 16 : 24
            Layout.alignment: Qt.AlignHCenter
            Layout.preferredWidth: body.narrow ? body.narrowCover : Math.max(48, Math.min(380, body.height - 132, Math.max(220, parent.width * 0.8)))
            Layout.preferredHeight: Layout.preferredWidth
            Item {
                anchors.fill: parent
                opacity: body.pageMotion.hostOpacity
                transform: Matrix4x4 {
                    matrix: pressure.surfaceMatrix
                }
                PlaybackAlbumCover {
                    id: albumCover
                    objectName: "playbackPageCover"
                    anchors.fill: parent
                    artworkOpacity: body.pageMotion.coverFlight ? 0 : 1
                    playback: body.playback
                    colors: body.colors
                    placeholderColor: body.colors.mutedSurface
                    resourceActive: body.resourceActive && !body.fullCover
                    layer.enabled: pressure.live && pressure.strength > 0 && GraphicsInfo.shaderType === GraphicsInfo.RhiShader && GraphicsInfo.api !== GraphicsInfo.Null
                    layer.effect: ShaderEffect {
                        property variant source
                        property real strength: pressure.strength
                        property real angle: pressure.angle * Math.PI / 180
                        property vector2d tilt: Qt.vector2d(pressure.pose.x / 12, pressure.pose.y / 12)
                        fragmentShader: "qrc:/qt/qml/EchoMusic/Playback/shaders/cover-highlight.frag.qsb"
                    }
                }
                EchoSurfaceShadow {
                    objectName: "playbackCoverShadow"
                    // One shadow follows the flight and remains in place
                    // on landing, without appearing as a new final layer.
                    x: body.pageMotion.coverFlight ? body.pageMotion.currentRect.x - body.pageMotion.largeRect.x : 0
                    y: body.pageMotion.coverFlight ? body.pageMotion.currentRect.y - body.pageMotion.largeRect.y : 0
                    width: parent.width
                    height: parent.height
                    surface: parent
                    z: -1
                    opacity: body.pageMotion.coverFlight ? body.pageMotion.cornerBlend : 1
                    radius: body.pageMotion.coverFlight ? body.pageMotion.smallRadius + (Theme.mediaRadius - body.pageMotion.smallRadius) * body.pageMotion.cornerBlend : Theme.mediaRadius
                    blur: 64 - 32 * Math.min(1, pressure.pressure)
                    offset: Qt.vector2d(0, 24 - 12 * Math.min(1, pressure.pressure))
                    color: Qt.rgba(0, 0, 0, 0.3 - 0.06 * Math.min(1, pressure.pressure))
                    transform: Scale {
                        xScale: body.pageMotion.coverFlight ? body.pageMotion.currentRect.width / Math.max(1, body.pageMotion.largeRect.width) : 1
                        yScale: body.pageMotion.coverFlight ? body.pageMotion.currentRect.height / Math.max(1, body.pageMotion.largeRect.height) : 1
                    }
                }
            }
        }
        EchoTextTagRow {
            objectName: "playbackPageTitle"
            visible: !body.narrow || !body.shortBody
            // Single-line metadata keeps its final line box even when
            // empty text has no Flow width during the first layout.
            Layout.preferredHeight: lineHeight
            opacity: body.pageMotion.hostOpacity * body.pageMotion.contentOpacity
            transform: Translate {
                y: body.pageMotion.contentOffset
            }
            fillTextWidth: true
            Layout.topMargin: 24
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.maximumWidth: 380 - 32
            Layout.alignment: Qt.AlignHCenter
            text: body.playback.title
            horizontalAlignment: Text.AlignHCenter
            color: body.colors.text
            lineHeight: 33
            font: Theme.font(22, Theme.boldWeight)
        }
        EchoTextTagRow {
            objectName: "playbackPageArtist"
            visible: !body.narrow || !body.shortBody
            Layout.preferredHeight: lineHeight
            opacity: body.pageMotion.hostOpacity * body.pageMotion.contentOpacity
            transform: Translate {
                y: body.pageMotion.contentOffset
            }
            fillTextWidth: true
            Layout.topMargin: 6
            Layout.bottomMargin: body.narrow ? 0 : 24
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.maximumWidth: 380 - 32
            Layout.alignment: Qt.AlignHCenter
            text: body.playback.artist
            horizontalAlignment: Text.AlignHCenter
            color: body.colors.secondaryText
            lineHeight: 21
            font: Theme.font(14, Theme.mediumWeight)
        }
        Item {
            visible: !body.narrow
            Layout.fillHeight: true
        }
    }
    Item {
        visible: body.fullCover
        Layout.preferredWidth: body.width * .46
        Layout.fillHeight: true
    }
    Item {
        id: lyricSide
        visible: !body.centered
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.minimumWidth: 0
        Layout.minimumHeight: 0
        readonly property real textInset: Math.max(12, body.pageHeight * .045, body.pageWidth * .0225) * body.playback.lyricAppearance.fontScale
        EchoUiColumn {
            id: heading
            partRole: "layout.playback"
            partKey: "fullCoverHeading"
            visible: body.fullCover
            anchors.left: parent.left
            anchors.leftMargin: parent.textInset
            anchors.right: parent.right
            anchors.rightMargin: body.overlayRightReserve
            spacing: 4
            opacity: body.pageMotion.hostOpacity * body.pageMotion.contentOpacity
            EchoTextTagRow {
                objectName: "fullCoverTitle"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.preferredHeight: lineHeight
                fillTextWidth: true
                text: body.playback.title
                color: body.colors.text
                lineHeight: 38
                font: Theme.font(28, Theme.boldWeight)
            }
            EchoTextTagRow {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.preferredHeight: lineHeight
                fillTextWidth: true
                text: body.playback.artist
                color: body.colors.secondaryText
                lineHeight: 24
                font: Theme.font(16, Theme.mediumWeight)
            }
        }
        Loader {
            anchors.fill: parent
            anchors.topMargin: body.fullCover ? heading.height + 24 : 0
            // Keep the lower page clear without letting the reserve
            // alter the GridLayout row or the cover's geometry.
            anchors.bottomMargin: body.lyricReserve
            opacity: body.pageMotion.hostOpacity * body.pageMotion.contentOpacity
            transform: Translate {
                y: body.pageMotion.contentOffset
            }
            // Destroy the native delegate pool on close/minimize.
            active: body.resourceActive && !body.centered
            sourceComponent: PlaybackLyricViewport {
                objectName: "playbackLyricViewport"
                edgeFade: body.fullCover ? 36 : 0
                fontSize: body.fullCover ? lyricSide.textInset : defaultFontSize
                playback: body.playback
                colors: body.colors
                renderTime: body.renderTime
                resourceActive: body.resourceActive
                pageWidth: body.pageWidth
                pageHeight: body.pageHeight
                overlayRightReserve: body.overlayRightReserve
            }
        }
    }
}
